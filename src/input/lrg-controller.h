/* lrg-controller.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Controller families: detection from the system's controller name and the
 * USB ids, button glyph names per family, preset input maps per family and
 * the LrgControllerMonitor that watches one gamepad slot and tells a game
 * when the family changes (a pad plugged in, swapped or removed).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lrg-enums.h"
#include "lrg-input.h"
#include "lrg-input-map.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Valve ids
 * ========================================================================== */

/**
 * LRG_CONTROLLER_VENDOR_VALVE:
 *
 * The USB vendor id of Valve (0x28de): Steam Controller, Steam Deck, the
 * Steam Virtual Gamepad and, by name, the Steam Frame's controllers.
 */
#define LRG_CONTROLLER_VENDOR_VALVE (0x28de)

/**
 * LRG_CONTROLLER_ENV_FAMILY:
 *
 * The environment variable ("LRG_CONTROLLER_FAMILY") that forces the family
 * a #LrgControllerMonitor reports, by nick (for example "steam-frame").  It
 * is the escape hatch for hardware the name and id tables do not know yet.
 */
#define LRG_CONTROLLER_ENV_FAMILY "LRG_CONTROLLER_FAMILY"

/* ==========================================================================
 * Family detection
 * ========================================================================== */

/**
 * lrg_controller_family_detect:
 * @name: (nullable): the controller name the system reports
 * @vendor: the USB vendor id, 0 when unknown
 * @product: the USB product id, 0 when unknown
 * @steam_deck_host: %TRUE when the game runs on a Steam Deck
 *
 * Works out the family of a connected controller.  The ids are tried first
 * (exact and reliable), then the name (case-insensitive substrings).  On a
 * Steam Deck host (see lrg_controller_is_steam_deck_host()) a pad that is
 * only the generic or Xbox 360 shaped virtual pad Steam Input presents for
 * every controller is reported as %LRG_CONTROLLER_FAMILY_STEAM_DECK, because
 * those are the Deck's own controls.  A pad nothing matches is
 * %LRG_CONTROLLER_FAMILY_GENERIC, never %LRG_CONTROLLER_FAMILY_UNKNOWN (that
 * means "nothing connected" and is the caller's to report).
 *
 * The Steam Frame's controllers are matched by name ("steam frame") and by
 * Valve's vendor id with a "frame" name; their product ids are not
 * documented anywhere this library could rely on.
 *
 * Returns: the family
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_family_detect (const gchar *name,
                                                  guint16      vendor,
                                                  guint16      product,
                                                  gboolean     steam_deck_host);

/**
 * lrg_controller_family_get_nick:
 * @family: a #LrgControllerFamily
 *
 * Returns: (transfer none): the stable nick ("xbox-series", "dualsense",
 *   "steam-deck", ...)
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_controller_family_get_nick (LrgControllerFamily family);

/**
 * lrg_controller_family_get_display_name:
 * @family: a #LrgControllerFamily
 *
 * Returns: (transfer none): a human readable name ("Xbox Series controller")
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_controller_family_get_display_name (LrgControllerFamily family);

/**
 * lrg_controller_family_from_nick:
 * @nick: a nick as lrg_controller_family_get_nick() returns it
 * @family: (out): the family
 *
 * Returns: %TRUE when @nick names a family
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_family_from_nick (const gchar         *nick,
                                          LrgControllerFamily *family);

/**
 * lrg_controller_family_get_gamepad_type:
 * @family: a #LrgControllerFamily
 *
 * The coarse #LrgGamepadType of a family (all Xbox families are
 * %LRG_GAMEPAD_TYPE_XBOX, the Steam families %LRG_GAMEPAD_TYPE_STEAM_DECK).
 *
 * Returns: the grouping
 */
LRG_AVAILABLE_IN_ALL
LrgGamepadType lrg_controller_family_get_gamepad_type (LrgControllerFamily family);

/**
 * lrg_controller_family_is_steam:
 * @family: a #LrgControllerFamily
 *
 * Returns: %TRUE for the Steam Controller, Deck and Frame families (whose
 *   back grips and on-screen keyboard hint a game may want to treat alike)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_family_is_steam (LrgControllerFamily family);

/**
 * lrg_controller_is_steam_deck_host:
 *
 * Whether this machine is a Steam Deck: the SteamDeck environment variable
 * is "1" (Steam sets it for games on the Deck), or the DMI product name is
 * "Jupiter" or "Galileo" (the LCD and OLED Deck) with board vendor Valve.
 *
 * Returns: %TRUE on a Steam Deck
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_is_steam_deck_host (void);

/**
 * lrg_controller_is_steam_deck_host_at:
 * @sysfs_root: (nullable): the directory holding class/input and
 *   devices/virtual/dmi (default "/sys")
 *
 * lrg_controller_is_steam_deck_host() against another sysfs tree (tests).
 *
 * Returns: %TRUE on a Steam Deck
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_is_steam_deck_host_at (const gchar *sysfs_root);

/**
 * lrg_controller_is_steam_frame_host:
 *
 * Whether this machine is a Steam Frame: SteamOS's "vr" variant
 * (ID=steamos and VARIANT_ID=vr in os-release).  The Frame has no DMI, so
 * the Deck's check cannot tell it.  The host's os-release is read too
 * (/run/host/etc/os-release), so a game in a distrobox or toolbox on the
 * Frame still knows it.
 *
 * Returns: %TRUE on a Steam Frame
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_is_steam_frame_host (void);

/**
 * lrg_controller_is_steam_frame_host_at:
 * @root: (nullable): the file system root the os-release files are read
 *   under (default "/")
 *
 * lrg_controller_is_steam_frame_host() against another tree (tests).
 *
 * Returns: %TRUE on a Steam Frame
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_is_steam_frame_host_at (const gchar *root);

/**
 * lrg_controller_host_family:
 *
 * The family of the machine's own controls: %LRG_CONTROLLER_FAMILY_STEAM_DECK
 * on a Steam Deck, %LRG_CONTROLLER_FAMILY_STEAM_FRAME on a Steam Frame,
 * else %LRG_CONTROLLER_FAMILY_UNKNOWN.  On those hosts Steam Input hands a
 * game one virtual Xbox 360 shaped pad for the built-in (or bundled)
 * controls; lrg_controller_family_detect_on_host() names it after the host.
 *
 * Returns: the host's family
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_host_family (void);

/**
 * lrg_controller_family_detect_on_host:
 * @name: (nullable): the controller name the system reports
 * @vendor: the USB vendor id, 0 when unknown
 * @product: the USB product id, 0 when unknown
 * @host: the host's family (lrg_controller_host_family()), or
 *   %LRG_CONTROLLER_FAMILY_UNKNOWN for an ordinary machine
 *
 * lrg_controller_family_detect() for any host: on a Steam Deck or a Steam
 * Frame host the generic or Xbox 360 shaped virtual pad of Steam Input
 * (and an unnamed pad) is reported as the host's family; a pad that names
 * itself as something else keeps its own.
 *
 * Returns: the family
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_family_detect_on_host (const gchar         *name,
                                                          guint16              vendor,
                                                          guint16              product,
                                                          LrgControllerFamily  host);

/**
 * lrg_controller_probe_is_gamepad:
 * @name: the device name the system reports
 * @sysfs_root: (nullable): the sysfs mount (default "/sys")
 *
 * Whether the Linux input device called @name has joystick or gamepad
 * buttons (BTN_JOYSTICK 0x120 .. BTN_THUMBR 0x13e in its
 * capabilities/key).  GLFW, and so raylib, takes any device with keys and
 * axes for a joystick: an ambient light sensor or a Bluetooth keyboard
 * with an absolute axis takes a pad slot ahead of the real pad on a Steam
 * Frame.  A name sysfs does not know (another system, a test's mock) is
 * taken as a pad.
 *
 * Returns: %FALSE only for a device found without such buttons
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_probe_is_gamepad (const gchar *name,
                                          const gchar *sysfs_root);

/**
 * lrg_controller_probe_usb_ids:
 * @name: the controller name the system reports
 * @sysfs_root: (nullable): the sysfs mount (default "/sys")
 * @vendor: (out) (optional): the USB vendor id
 * @product: (out) (optional): the USB product id
 *
 * Finds the Linux input device called @name under
 * @sysfs_root/class/input/input*, and reads its id/vendor and id/product.
 * Works for USB, Bluetooth and Steam Input pads alike, whatever index
 * raylib gave them.  Elsewhere (no such directory) it fails.
 *
 * Returns: %TRUE when a device of that name with ids was found
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_probe_usb_ids (const gchar *name,
                                       const gchar *sysfs_root,
                                       guint16     *vendor,
                                       guint16     *product);

/* ==========================================================================
 * Glyphs
 * ========================================================================== */

/**
 * lrg_controller_has_control:
 * @family: a #LrgControllerFamily
 * @control: a #LrgControllerControl
 *
 * Returns: %TRUE when pads of @family have @control (every family has the
 *   standard buttons; only some have back paddles, a touchpad, ...)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_has_control (LrgControllerFamily  family,
                                     LrgControllerControl control);

/**
 * lrg_controller_get_glyph:
 * @family: a #LrgControllerFamily
 * @control: a #LrgControllerControl
 *
 * The label printed on @control for @family: "A", "Cross", "L4", "Share".
 *
 * Returns: (transfer none) (nullable): the label, %NULL when @family lacks
 *   @control
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_controller_get_glyph (LrgControllerFamily  family,
                                        LrgControllerControl control);

/**
 * lrg_controller_get_button_glyph:
 * @family: a #LrgControllerFamily
 * @button: a #GrlGamepadButton
 *
 * lrg_controller_get_glyph() for a standard button.  An unknown family
 * uses the generic (Xbox) labels.
 *
 * Returns: (transfer none): the label ("Unknown" for no button)
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_controller_get_button_glyph (LrgControllerFamily family,
                                               GrlGamepadButton    button);

/**
 * lrg_controller_get_axis_glyph:
 * @family: a #LrgControllerFamily
 * @axis: a #GrlGamepadAxis
 *
 * Returns: (transfer none): the label of a stick or trigger axis
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_controller_get_axis_glyph (LrgControllerFamily family,
                                             GrlGamepadAxis      axis);

/* ==========================================================================
 * Presets
 * ========================================================================== */

/**
 * lrg_controller_preset_get_roles:
 *
 * The roles every family's preset defines, as a %NULL-terminated array:
 * "move-up", "move-down", "move-left", "move-right" (left stick),
 * "look-up", "look-down", "look-left", "look-right" (right stick),
 * "confirm", "cancel" (the family's confirm and cancel buttons), "face-south",
 * "face-east", "face-west", "face-north" (the face buttons by position),
 * "page-previous",
 * "page-next", "trigger-left", "trigger-right", "view", "menu", "guide",
 * "stick-left-click", "stick-right-click", "dpad-up", "dpad-down",
 * "dpad-left", "dpad-right".
 *
 * Returns: (transfer none): the role names
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_controller_preset_get_roles (void);

/**
 * lrg_controller_preset_lookup:
 * @family: a #LrgControllerFamily
 * @role: a role from lrg_controller_preset_get_roles()
 * @is_axis: (out): %TRUE when the role is a stick direction
 * @code: (out): the #GrlGamepadButton, or the #GrlGamepadAxis for an axis
 * @positive: (out): for an axis, whether the role is the positive direction
 *
 * Looks up what a family's preset binds a role to.  The families share the
 * physical layout except that the Switch Pro controller confirms with its
 * right face button (its A) and cancels with the bottom one (its B), the
 * Nintendo convention, so a "confirm" press always lands on the button
 * whose glyph the family calls A, Cross or A.  The positional roles
 * ("face-south", "face-east", ...) never swap.
 *
 * Returns: %TRUE when @role is known
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_preset_lookup (LrgControllerFamily  family,
                                       const gchar         *role,
                                       gboolean            *is_axis,
                                       gint                *code,
                                       gboolean            *positive);

/**
 * lrg_controller_preset_new_map:
 * @family: a #LrgControllerFamily
 * @gamepad: the gamepad index (0-3) the bindings read
 *
 * Builds an #LrgInputMap of the family's preset: one action per role
 * (named like the role) bound to its button, or to its stick direction at
 * a 0.5 threshold.
 *
 * Returns: (transfer full): a new #LrgInputMap
 */
LRG_AVAILABLE_IN_ALL
LrgInputMap * lrg_controller_preset_new_map (LrgControllerFamily family,
                                             gint                gamepad);

/* ==========================================================================
 * Motion
 * ========================================================================== */

/**
 * LrgControllerMotion:
 * @gyro_x: angular velocity around the X axis (pitch), degrees per second
 * @gyro_y: angular velocity around the Y axis (yaw), degrees per second
 * @gyro_z: angular velocity around the Z axis (roll), degrees per second
 * @accel_x: acceleration along X, in g (1.0 is gravity)
 * @accel_y: acceleration along Y, in g
 * @accel_z: acceleration along Z, in g
 * @timestamp_us: the sensor's clock at the sample, microseconds; only the
 *   difference between two samples means anything
 *
 * One motion sensor sample of a controller (#LrgInputSteamController, or
 * Steam Input through #LrgSteamInput).  The axes follow the Linux input
 * convention for the controller held flat in both hands: X to the right,
 * Y away from the player, Z up.
 *
 * Since: 0.33
 */
typedef struct _LrgControllerMotion LrgControllerMotion;

struct _LrgControllerMotion
{
	gfloat gyro_x;
	gfloat gyro_y;
	gfloat gyro_z;
	gfloat accel_x;
	gfloat accel_y;
	gfloat accel_z;
	gint64 timestamp_us;
};

#define LRG_TYPE_CONTROLLER_MOTION (lrg_controller_motion_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_controller_motion_get_type (void) G_GNUC_CONST;

/**
 * lrg_controller_motion_copy:
 * @self: an #LrgControllerMotion
 *
 * Returns: (transfer full): a copy of @self
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgControllerMotion * lrg_controller_motion_copy (const LrgControllerMotion *self);

/**
 * lrg_controller_motion_free:
 * @self: (nullable): an #LrgControllerMotion
 *
 * Frees a motion sample made by lrg_controller_motion_copy().
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_controller_motion_free (LrgControllerMotion *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgControllerMotion, lrg_controller_motion_free)

/* ==========================================================================
 * Slot family resolver
 * ========================================================================== */

/**
 * LrgControllerFamilyResolver:
 * @gamepad: the gamepad index (0-3)
 * @user_data: the data given to lrg_controller_set_family_resolver()
 *
 * Tells which family really sits behind a gamepad slot, when something
 * outside the system's device list knows better.  Steam Input is the case
 * it exists for: under Steam every controller reaches the game as Steam's
 * Xbox 360 shaped virtual pad, and only ISteamInput knows it is a Steam
 * Controller (see #LrgSteamInput).
 *
 * Returns: the family of the controller in @gamepad, or
 *   %LRG_CONTROLLER_FAMILY_UNKNOWN when the resolver does not know
 *
 * Since: 0.33
 */
typedef LrgControllerFamily (*LrgControllerFamilyResolver) (gint     gamepad,
                                                            gpointer user_data);

/**
 * lrg_controller_set_family_resolver:
 * @resolver: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the resolver, or %NULL to remove it
 * @user_data: data for @resolver
 * @destroy: (nullable): frees @user_data when the resolver is replaced or
 *   removed
 *
 * Installs the process-wide slot family resolver.  Every
 * #LrgControllerMonitor asks it at each poll; an answer other than
 * %LRG_CONTROLLER_FAMILY_UNKNOWN wins over detection by name and ids, while
 * lrg_controller_monitor_set_family_override() and the
 * %LRG_CONTROLLER_ENV_FAMILY variable still win over the resolver.
 * Main-thread only, like the monitors that read it.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_controller_set_family_resolver (LrgControllerFamilyResolver resolver,
                                         gpointer                    user_data,
                                         GDestroyNotify              destroy);

/**
 * lrg_controller_clear_family_resolver:
 * @resolver: (scope call): the resolver that was installed
 * @user_data: the data it was installed with
 *
 * Removes the slot family resolver only while it is still @resolver with
 * @user_data, so an owner that goes away does not remove a resolver
 * someone installed after it.
 *
 * Returns: %TRUE when it was removed
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_clear_family_resolver (LrgControllerFamilyResolver resolver,
                                               gpointer                    user_data);

/**
 * lrg_controller_resolve_family:
 * @gamepad: the gamepad index (0-3)
 *
 * Asks the installed resolver (see lrg_controller_set_family_resolver()).
 *
 * Returns: its answer, %LRG_CONTROLLER_FAMILY_UNKNOWN without a resolver
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_resolve_family (gint gamepad);

/* ==========================================================================
 * LrgControllerMonitor
 * ========================================================================== */

#define LRG_TYPE_CONTROLLER_MONITOR (lrg_controller_monitor_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgControllerMonitor, lrg_controller_monitor, LRG, CONTROLLER_MONITOR, GObject)

/**
 * LrgControllerMonitor:
 *
 * Watches one gamepad slot of an #LrgInput.  Call lrg_controller_monitor_poll()
 * once per frame: when the slot's controller appears, changes or goes away
 * the family is detected again and #LrgControllerMonitor::family-changed is
 * emitted.  Detection is re-run only when the connection or the reported
 * name changes, so polling is cheap.
 *
 * The family can be forced by the %LRG_CONTROLLER_ENV_FAMILY environment
 * variable or lrg_controller_monitor_set_family_override().  Short of that,
 * an installed slot family resolver (lrg_controller_set_family_resolver(),
 * for example Steam Input's) wins over detection; it is asked at every
 * poll, so its answer can change while the pad stays connected.
 */

/**
 * lrg_controller_monitor_new:
 * @input: (transfer none): the #LrgInput to watch (the real gamepad source or
 *   an #LrgInputMock)
 * @gamepad: the gamepad index (0-3)
 *
 * Returns: (transfer full): a new #LrgControllerMonitor
 */
LRG_AVAILABLE_IN_ALL
LrgControllerMonitor * lrg_controller_monitor_new (LrgInput *input,
                                                   gint      gamepad);

/**
 * lrg_controller_monitor_poll:
 * @self: an #LrgControllerMonitor
 *
 * Reads the slot and emits #LrgControllerMonitor::family-changed when the
 * family differs from the last poll.
 *
 * Returns: %TRUE when the family changed
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_monitor_poll (LrgControllerMonitor *self);

/**
 * lrg_controller_monitor_get_family:
 * @self: an #LrgControllerMonitor
 *
 * Returns: the family as of the last poll, %LRG_CONTROLLER_FAMILY_UNKNOWN
 *   while nothing is connected
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_monitor_get_family (LrgControllerMonitor *self);

/**
 * lrg_controller_monitor_is_connected:
 * @self: an #LrgControllerMonitor
 *
 * Returns: %TRUE when a controller was connected at the last poll
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_monitor_is_connected (LrgControllerMonitor *self);

/**
 * lrg_controller_monitor_get_name:
 * @self: an #LrgControllerMonitor
 *
 * Returns: (transfer none) (nullable): the name the controller reports
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_controller_monitor_get_name (LrgControllerMonitor *self);

/**
 * lrg_controller_monitor_get_ids:
 * @self: an #LrgControllerMonitor
 * @vendor: (out) (optional): the USB vendor id
 * @product: (out) (optional): the USB product id
 *
 * Returns: %TRUE when the ids of the connected controller are known
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_monitor_get_ids (LrgControllerMonitor *self,
                                         guint16              *vendor,
                                         guint16              *product);

/**
 * lrg_controller_monitor_get_steam_deck_host:
 * @self: an #LrgControllerMonitor
 *
 * Returns: whether the monitor treats this machine as a Steam Deck
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_controller_monitor_get_steam_deck_host (LrgControllerMonitor *self);

/**
 * lrg_controller_monitor_set_steam_deck_host:
 * @self: an #LrgControllerMonitor
 * @steam_deck_host: whether this machine is a Steam Deck
 *
 * Overrides the host detection (the default asks
 * lrg_controller_is_steam_deck_host() once).  The family is detected again
 * at the next poll.
 */
LRG_AVAILABLE_IN_ALL
void lrg_controller_monitor_set_steam_deck_host (LrgControllerMonitor *self,
                                                 gboolean              steam_deck_host);

/**
 * lrg_controller_monitor_get_host_family:
 * @self: an #LrgControllerMonitor
 *
 * Returns: the host family the monitor names virtual pads after
 *   (%LRG_CONTROLLER_FAMILY_STEAM_DECK, %LRG_CONTROLLER_FAMILY_STEAM_FRAME
 *   or %LRG_CONTROLLER_FAMILY_UNKNOWN); lrg_controller_host_family() at
 *   construction
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_monitor_get_host_family (LrgControllerMonitor *self);

/**
 * lrg_controller_monitor_set_host_family:
 * @self: an #LrgControllerMonitor
 * @host: the host's family, or %LRG_CONTROLLER_FAMILY_UNKNOWN
 *
 * Overrides host detection (tests, or a user who knows better).  The
 * family is detected again on the next poll.
 */
LRG_AVAILABLE_IN_ALL
void lrg_controller_monitor_set_host_family (LrgControllerMonitor *self,
                                             LrgControllerFamily   host);

/**
 * lrg_controller_monitor_set_family_override:
 * @self: an #LrgControllerMonitor
 * @family: the family to report while a controller is connected, or
 *   %LRG_CONTROLLER_FAMILY_UNKNOWN to detect again
 *
 * Forces the family (a user's choice in an options menu).
 */
LRG_AVAILABLE_IN_ALL
void lrg_controller_monitor_set_family_override (LrgControllerMonitor *self,
                                                 LrgControllerFamily   family);

/**
 * lrg_controller_monitor_get_family_override:
 * @self: an #LrgControllerMonitor
 *
 * Returns: the forced family, %LRG_CONTROLLER_FAMILY_UNKNOWN for none
 */
LRG_AVAILABLE_IN_ALL
LrgControllerFamily lrg_controller_monitor_get_family_override (LrgControllerMonitor *self);

G_END_DECLS
