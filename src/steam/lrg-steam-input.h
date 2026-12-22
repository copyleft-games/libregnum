/* lrg-steam-input.h - Steam Input (ISteamInput) wrapper
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * What Steam Input knows about the controllers of a game that runs under
 * Steam: which kind each one really is (Steam hands the game an Xbox 360
 * shaped virtual pad for all of them), their motion sensors, and their
 * rumble.
 */

#ifndef LRG_STEAM_INPUT_H
#define LRG_STEAM_INPUT_H

#include <glib-object.h>
#include <gio/gio.h>
#include "lrg-steam-client.h"
#include "../lrg-version.h"
#include "../lrg-enums.h"
#include "../input/lrg-controller.h"
#include "lrg-steam-input-manifest.h"

G_BEGIN_DECLS

#define LRG_TYPE_STEAM_INPUT (lrg_steam_input_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSteamInput, lrg_steam_input, LRG, STEAM_INPUT, GObject)

/**
 * LrgSteamInput:
 *
 * Steam Input for a game running under the Steam client.  While Steam
 * runs it owns every controller: the kernel's hid-steam devices go quiet
 * and the game sees one Xbox 360 shaped virtual pad per controller (what
 * #LrgInputGamepad reads).  #LrgSteamInput tells the game what is really
 * there and reaches what the virtual pad cannot carry:
 *
 * - lrg_steam_input_start() initialises ISteamInput and installs a slot
 *   family resolver (lrg_controller_set_family_resolver()), so every
 *   #LrgControllerMonitor names the virtual pad after the real controller
 *   (%LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026 rather than
 *   %LRG_CONTROLLER_FAMILY_XBOX_360) and the game shows the right glyphs.
 * - lrg_steam_input_get_motion() reads the gyro and accelerometer.
 * - lrg_steam_input_trigger_vibration() rumbles the pad.
 *
 * Gamepad slots are Steam's gamepad indices
 * (ISteamInput::GetControllerForGamepadIndex), which are the order of the
 * virtual pads; with no other joystick attached that is also raylib's slot
 * order.  The buttons, trackpads and grips under Steam still come through
 * the virtual pad, as the player's Steam Input configuration maps them;
 * reading them as actions needs an In-Game Actions manifest, which this
 * class does not set up.
 *
 * Steam pumps Steam Input from lrg_steam_service_run_callbacks(), so call
 * that once per frame as usual.  Without Steam support compiled in
 * (STEAM=0), lrg_steam_input_start() fails with %G_IO_ERROR_NOT_SUPPORTED
 * and everything else reports nothing.
 *
 * Since: 0.33
 */

/**
 * lrg_steam_input_new:
 * @client: an #LrgSteamClient
 *
 * Creates the Steam Input wrapper.  Nothing starts until
 * lrg_steam_input_start().
 *
 * Returns: (transfer full): a new #LrgSteamInput
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgSteamInput *
lrg_steam_input_new (LrgSteamClient *client);

/**
 * lrg_steam_input_start:
 * @self: an #LrgSteamInput
 * @error: return location for a #GError
 *
 * Initialises ISteamInput (the client must be initialised) and installs
 * the slot family resolver.  Starting twice is harmless.
 *
 * Returns: %TRUE when Steam Input runs
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_start (LrgSteamInput  *self,
                       GError        **error);

/**
 * lrg_steam_input_stop:
 * @self: an #LrgSteamInput
 *
 * Removes the slot family resolver (if it is this object's) and shuts
 * Steam Input down.  Disposing the object stops it too.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void
lrg_steam_input_stop (LrgSteamInput *self);

/**
 * lrg_steam_input_is_running:
 * @self: an #LrgSteamInput
 *
 * Returns: %TRUE between a successful lrg_steam_input_start() and
 *   lrg_steam_input_stop()
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_is_running (LrgSteamInput *self);

/**
 * lrg_steam_input_get_controller_count:
 * @self: an #LrgSteamInput
 *
 * Returns: the number of controllers Steam Input has connected, 0 when not
 *   running
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_steam_input_get_controller_count (LrgSteamInput *self);

/**
 * lrg_steam_input_get_family:
 * @self: an #LrgSteamInput
 * @gamepad: the gamepad index (0-3)
 *
 * The family of the controller behind Steam's virtual pad @gamepad (see
 * lrg_steam_input_family_from_type()).
 *
 * Returns: the family, %LRG_CONTROLLER_FAMILY_UNKNOWN when Steam Input does
 *   not run or the slot is empty
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily
lrg_steam_input_get_family (LrgSteamInput *self,
                            gint           gamepad);

/**
 * lrg_steam_input_get_motion:
 * @self: an #LrgSteamInput
 * @gamepad: the gamepad index (0-3)
 * @motion: (out caller-allocates): the latest motion sample
 *
 * Reads the controller's gyro (degrees per second) and accelerometer (g)
 * in the axes #LrgControllerMotion documents.  Steam Input gives no sensor
 * timestamp, so @motion's timestamp is the monotonic clock at the call:
 * lrg_gyro_aim_update() then integrates over the frame time.
 *
 * Returns: %TRUE when the slot has a controller; @motion is zeroed
 *   otherwise
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_get_motion (LrgSteamInput       *self,
                            gint                 gamepad,
                            LrgControllerMotion *motion);

/**
 * lrg_steam_input_trigger_vibration:
 * @self: an #LrgSteamInput
 * @gamepad: the gamepad index (0-3)
 * @left: the left (strong) motor, 0.0 to 1.0; 0 stops it
 * @right: the right (weak) motor, 0.0 to 1.0; 0 stops it
 *
 * Starts rumble through Steam Input; it runs until set to 0 again.  On a
 * Steam Controller Steam plays it on the trackpad haptics.
 *
 * Returns: %TRUE when the slot has a controller
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_trigger_vibration (LrgSteamInput *self,
                                   gint           gamepad,
                                   gdouble        left,
                                   gdouble        right);

/**
 * lrg_steam_input_family_from_type:
 * @steam_input_type: an ESteamInputType value from the Steam SDK (1.65):
 *   1 Steam Controller (2015), 2 Xbox 360, ... 14 Steam Deck, 17 Steam
 *   Controller (2026), 18 Steam Frame controllers
 *
 * Maps a Steam Input controller type to a family.  Types without a family
 * of their own (unknown, mobile touch, other SteamOS handhelds) and types
 * newer than SDK 1.65 give %LRG_CONTROLLER_FAMILY_UNKNOWN, which leaves
 * the slot to detection by name and ids.
 *
 * Returns: the family, or %LRG_CONTROLLER_FAMILY_UNKNOWN
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily
lrg_steam_input_family_from_type (gint steam_input_type);

/**
 * lrg_steam_input_set_manifest:
 * @self: an #LrgSteamInput
 * @manifest: the game's actions
 * @directory: where to write the manifest and its configurations (a
 *   per-user data directory, for example)
 * @error: return location for a #GError
 *
 * Writes @manifest (lrg_steam_input_manifest_write()) and hands it to
 * Steam Input with SetInputActionManifestFilePath, now when Steam Input
 * runs, else at lrg_steam_input_start().  Valve documents that override as
 * a development aid; a shipped game sets its manifest in the Steamworks
 * partner site ("Custom Configuration (Bundled with game)"), pointing at
 * the same files shipped in its depot.
 *
 * Returns: %TRUE when the files were written (and, when Steam Input runs,
 *   Steam accepted them)
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_set_manifest (LrgSteamInput          *self,
                              LrgSteamInputManifest  *manifest,
                              const gchar            *directory,
                              GError                **error);

/**
 * lrg_steam_input_get_manifest:
 * @self: an #LrgSteamInput
 *
 * Returns: (transfer none) (nullable): the manifest set with
 *   lrg_steam_input_set_manifest()
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgSteamInputManifest *
lrg_steam_input_get_manifest (LrgSteamInput *self);

/**
 * lrg_steam_input_get_manifest_path:
 * @self: an #LrgSteamInput
 *
 * Returns: (transfer none) (nullable): the absolute path the manifest was
 *   written to
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_steam_input_get_manifest_path (LrgSteamInput *self);

/**
 * lrg_steam_input_activate_action_set:
 * @self: an #LrgSteamInput
 * @gamepad: the gamepad index (0-3), or -1 for every controller
 * @set_name: an action set of the manifest
 *
 * Makes @set_name the active action set (menus, driving, on foot); only
 * its actions report.  Steam starts with the manifest's first set.
 *
 * Returns: %TRUE when Steam knows the set and the controller
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_activate_action_set (LrgSteamInput *self,
                                     gint           gamepad,
                                     const gchar   *set_name);

/**
 * lrg_steam_input_is_action_down:
 * @self: an #LrgSteamInput
 * @gamepad: the gamepad index (0-3)
 * @set_name: the action set
 * @action_name: a digital action of it (the #LrgInputMap's name)
 *
 * Returns: %TRUE while the action is held and its set is active
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_is_action_down (LrgSteamInput *self,
                                gint           gamepad,
                                const gchar   *set_name,
                                const gchar   *action_name);

/**
 * lrg_steam_input_get_analog_action:
 * @self: an #LrgSteamInput
 * @gamepad: the gamepad index (0-3)
 * @set_name: the action set
 * @action_name: an analog trigger or stick action of it
 * @x: (out) (optional): the value (a trigger's 0.0 to 1.0; a stick's
 *   -1.0 to 1.0, right positive; a look action's mouse-like delta)
 * @y: (out) (optional): a stick's vertical value, up positive (Steam's
 *   convention, unlike raylib's); 0 for a trigger
 *
 * Returns: %TRUE when the action's set is active
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_get_analog_action (LrgSteamInput *self,
                                   gint           gamepad,
                                   const gchar   *set_name,
                                   const gchar   *action_name,
                                   gfloat        *x,
                                   gfloat        *y);

G_END_DECLS

#endif /* LRG_STEAM_INPUT_H */
