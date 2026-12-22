/* lrg-input-steam-controller.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Valve controllers read straight from the Linux kernel's hid-steam evdev
 * devices: the 2015 and 2026 Steam Controllers and the Steam Deck, with
 * their trackpads, back grips, quick access button, analog triggers and
 * motion sensors, none of which raylib/GLFW can report.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lrg-enums.h"
#include "lrg-input.h"
#include "lrg-controller.h"

G_BEGIN_DECLS

/**
 * LRG_INPUT_STEAM_CONTROLLER_MAX_PADS:
 *
 * The number of pad slots an #LrgInputSteamController has (0-3), the same
 * as the gamepad slots of every other #LrgInput.
 *
 * Since: 0.33
 */
#define LRG_INPUT_STEAM_CONTROLLER_MAX_PADS (4)

#define LRG_TYPE_INPUT_STEAM_CONTROLLER (lrg_input_steam_controller_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgInputSteamController, lrg_input_steam_controller, LRG, INPUT_STEAM_CONTROLLER, LrgInput)

/**
 * LrgInputSteamController:
 *
 * An #LrgInput that reads Valve's controllers from the Linux kernel's
 * hid-steam driver (Linux 7.3 or newer for the 2026 Steam Controller), with
 * no Steam client needed.  It finds them under class/input in sysfs (vendor
 * 0x28de with a Steam Controller or Steam Deck product id), opens the
 * gamepad's event node and its "Motion Sensors" sibling, and drains them on
 * every lrg_input_poll().
 *
 * The standard buttons and sticks come through the #LrgInput gamepad API,
 * so input maps and presets work unchanged.  The rest, which raylib cannot
 * see, has its own API: the trackpads (lrg_input_steam_controller_get_trackpad()),
 * the back grips, quick access button and pad clicks
 * (lrg_input_steam_controller_is_control_down()), the analog triggers
 * (lrg_input_steam_controller_get_trigger()) and the gyro and accelerometer
 * (lrg_input_steam_controller_get_motion()).
 *
 * Pads take the first free slot in the order they are found and keep it
 * until unplugged.  The source rescans for new pads once a second (see
 * lrg_input_steam_controller_set_rescan_interval()).  Everything fails
 * soft: off Linux, without permission to open the nodes, or with nothing
 * plugged in, no pad is available.
 *
 * While the Steam client runs it owns the controller (hidraw) and the
 * kernel stops sending events: read the pad through Steam Input then (see
 * #LrgSteamInput).  The Steam Deck and the 2026 pad also stay silent in
 * their "lizard" mouse mode until the Menu (start) button is held for about
 * half a second, or the hid_steam module's lizard_mode parameter is 0.
 *
 * Since: 0.33
 */

/* ==========================================================================
 * Construction
 * ========================================================================== */

/**
 * lrg_input_steam_controller_new:
 *
 * Creates a source reading /sys and /dev/input.  It scans for pads at the
 * first poll.
 *
 * Returns: (transfer full): a new #LrgInputSteamController
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgInput * lrg_input_steam_controller_new (void);

/**
 * lrg_input_steam_controller_new_with_roots:
 * @sysfs_root: (nullable): the sysfs mount (default "/sys")
 * @dev_root: (nullable): the directory with the eventN nodes (default
 *   "/dev/input")
 *
 * lrg_input_steam_controller_new() against other trees (tests).
 *
 * Returns: (transfer full): a new #LrgInputSteamController
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgInput * lrg_input_steam_controller_new_with_roots (const gchar *sysfs_root,
                                                      const gchar *dev_root);

/* ==========================================================================
 * Pads
 * ========================================================================== */

/**
 * lrg_input_steam_controller_rescan:
 * @self: an #LrgInputSteamController
 *
 * Looks for pads now: opens new ones in the first free slots and frees the
 * slots of pads that are gone.  lrg_input_poll() does this by itself every
 * rescan interval.
 *
 * Returns: the number of pads connected afterwards
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gint lrg_input_steam_controller_rescan (LrgInputSteamController *self);

/**
 * lrg_input_steam_controller_get_pad_count:
 * @self: an #LrgInputSteamController
 *
 * Returns: the number of pads connected
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gint lrg_input_steam_controller_get_pad_count (LrgInputSteamController *self);

/**
 * lrg_input_steam_controller_get_family:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 *
 * Returns: %LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER (2015),
 *   %LRG_CONTROLLER_FAMILY_STEAM_CONTROLLER_2026,
 *   %LRG_CONTROLLER_FAMILY_STEAM_DECK, or %LRG_CONTROLLER_FAMILY_UNKNOWN
 *   for an empty slot
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_input_steam_controller_get_family (LrgInputSteamController *self,
                                                           gint                     pad);

/**
 * lrg_input_steam_controller_get_event_node:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 *
 * Returns: (transfer none) (nullable): the gamepad's event node, such as
 *   "/dev/input/event21", %NULL for an empty slot
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_input_steam_controller_get_event_node (LrgInputSteamController *self,
                                                         gint                     pad);

/**
 * lrg_input_steam_controller_has_motion:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 *
 * Returns: %TRUE when the pad's motion sensors device is open
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_has_motion (LrgInputSteamController *self,
                                                gint                     pad);

/* ==========================================================================
 * Controls
 * ========================================================================== */

/**
 * lrg_input_steam_controller_is_control_down:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @control: a button-like #LrgControllerControl: any of the standard
 *   buttons, the back grips, %LRG_CONTROLLER_CONTROL_QUICK_ACCESS,
 *   %LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD_CLICK or
 *   %LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD_CLICK
 *
 * Whether @control is held.  The triggers count as held past a light press
 * (a quarter of their travel), like raylib's trigger buttons.  The 2015
 * pad reports no left trackpad click of its own: its left pad clicks as
 * the d-pad.
 *
 * Returns: %TRUE while held
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_is_control_down (LrgInputSteamController *self,
                                                     gint                     pad,
                                                     LrgControllerControl     control);

/**
 * lrg_input_steam_controller_is_control_pressed:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @control: a button-like #LrgControllerControl
 *
 * Returns: %TRUE when @control went down in the last poll
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_is_control_pressed (LrgInputSteamController *self,
                                                        gint                     pad,
                                                        LrgControllerControl     control);

/**
 * lrg_input_steam_controller_is_control_released:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @control: a button-like #LrgControllerControl
 *
 * Returns: %TRUE when @control went up in the last poll
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_is_control_released (LrgInputSteamController *self,
                                                         gint                     pad,
                                                         LrgControllerControl     control);

/**
 * lrg_input_steam_controller_get_trigger:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @trigger: %LRG_CONTROLLER_CONTROL_LEFT_TRIGGER or
 *   %LRG_CONTROLLER_CONTROL_RIGHT_TRIGGER
 *
 * The trigger's analog travel.  (lrg_input_get_gamepad_axis() reports the
 * same travel the way raylib does, -1.0 released to 1.0 pulled.)
 *
 * Returns: 0.0 (released) to 1.0 (pulled all the way)
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_input_steam_controller_get_trigger (LrgInputSteamController *self,
                                               gint                     pad,
                                               LrgControllerControl     trigger);

/**
 * lrg_input_steam_controller_get_trackpad:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @trackpad: %LRG_CONTROLLER_CONTROL_LEFT_TRACKPAD or
 *   %LRG_CONTROLLER_CONTROL_RIGHT_TRACKPAD
 * @x: (out) (optional): the touch position, -1.0 (left) to 1.0 (right)
 * @y: (out) (optional): the touch position, -1.0 (top) to 1.0 (bottom),
 *   the sticks' convention
 * @touched: (out) (optional): whether a thumb is on the pad
 * @clicked: (out) (optional): whether the pad is pressed in
 *
 * Reads a trackpad.  The kernel reports no capacitive touch for the Deck
 * and the 2026 pad, only a position it zeroes when the thumb lifts, so
 * there "touched" means "away from the dead centre"; the 2015 pad reports
 * touch.  Untouched, the position is 0.0.
 *
 * Returns: %TRUE when the pad is connected and has that trackpad
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_get_trackpad (LrgInputSteamController *self,
                                                  gint                     pad,
                                                  LrgControllerControl     trackpad,
                                                  gfloat                  *x,
                                                  gfloat                  *y,
                                                  gboolean                *touched,
                                                  gboolean                *clicked);

/**
 * lrg_input_steam_controller_get_motion:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @motion: (out caller-allocates): the latest motion sample
 *
 * Reads the gyro and accelerometer, scaled by the resolutions the kernel
 * reports (16 units per degree per second and 16384 per g for hid-steam).
 * A wireless pad only streams motion while the sensors node is open, which
 * this source keeps it.
 *
 * Returns: %TRUE when the pad has motion sensors open; @motion is zeroed
 *   otherwise
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_get_motion (LrgInputSteamController *self,
                                                gint                     pad,
                                                LrgControllerMotion     *motion);

/* ==========================================================================
 * Rumble
 * ========================================================================== */

/**
 * lrg_input_steam_controller_rumble:
 * @self: an #LrgInputSteamController
 * @pad: the pad slot (0-3)
 * @strong: the strong (left, low frequency) actuator, 0.0 to 1.0
 * @weak: the weak (right, high frequency) actuator, 0.0 to 1.0
 * @duration_ms: how long, in milliseconds (at most 65535)
 * @error: return location for a #GError
 *
 * Rumbles the pad through its event node (the kernel's FF_RUMBLE).  The
 * Steam Deck and the 2026 pad have it; the 2015 pad has no force feedback
 * in hid-steam and fails with %G_IO_ERROR_NOT_SUPPORTED.
 *
 * Returns: %TRUE when the effect started
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_input_steam_controller_rumble (LrgInputSteamController  *self,
                                            gint                      pad,
                                            gdouble                   strong,
                                            gdouble                   weak,
                                            guint                     duration_ms,
                                            GError                  **error);

/* ==========================================================================
 * Settings
 * ========================================================================== */

/**
 * lrg_input_steam_controller_set_dead_zone:
 * @self: an #LrgInputSteamController
 * @dead_zone: the stick dead zone, 0.0 to 1.0
 *
 * Sets the dead zone of the sticks as reported through
 * lrg_input_get_gamepad_axis(), rescaled like #LrgInputGamepad does
 * (default 0.1).  Trackpads and triggers are not affected.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_input_steam_controller_set_dead_zone (LrgInputSteamController *self,
                                               gfloat                   dead_zone);

/**
 * lrg_input_steam_controller_get_dead_zone:
 * @self: an #LrgInputSteamController
 *
 * Returns: the stick dead zone
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_input_steam_controller_get_dead_zone (LrgInputSteamController *self);

/**
 * lrg_input_steam_controller_set_rescan_interval:
 * @self: an #LrgInputSteamController
 * @seconds: seconds between automatic rescans; 0 or less turns them off
 *   (lrg_input_steam_controller_rescan() still works)
 *
 * Default: 1.0.  A pad that is unplugged is noticed at once (its node
 * reports the error), a new pad within this interval.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_input_steam_controller_set_rescan_interval (LrgInputSteamController *self,
                                                     gdouble                  seconds);

/**
 * lrg_input_steam_controller_get_rescan_interval:
 * @self: an #LrgInputSteamController
 *
 * Returns: the seconds between automatic rescans
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_input_steam_controller_get_rescan_interval (LrgInputSteamController *self);

G_END_DECLS
