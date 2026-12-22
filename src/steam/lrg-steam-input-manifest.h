/* lrg-steam-input-manifest.h - Steam Input action manifests from input maps
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Builds the Steam Input "Action Manifest" (In-Game Actions) of a game from
 * its LrgInputMaps, with default controller configurations generated from
 * the maps' gamepad bindings.  Pure text generation: built and usable with
 * or without Steam support.
 */

#ifndef LRG_STEAM_INPUT_MANIFEST_H
#define LRG_STEAM_INPUT_MANIFEST_H

#include <glib-object.h>
#include <gio/gio.h>
#include "../lrg-version.h"
#include "../lrg-enums.h"
#include "../input/lrg-input-map.h"

G_BEGIN_DECLS

/**
 * LRG_STEAM_INPUT_MANIFEST_FILE_NAME:
 *
 * The file name lrg_steam_input_manifest_write() gives the manifest
 * ("steam_input_manifest.vdf").
 *
 * Since: 0.33
 */
#define LRG_STEAM_INPUT_MANIFEST_FILE_NAME "steam_input_manifest.vdf"

/**
 * LRG_STEAM_INPUT_MANIFEST_ERROR:
 *
 * The error domain of #LrgSteamInputManifest.
 *
 * Since: 0.33
 */
#define LRG_STEAM_INPUT_MANIFEST_ERROR (lrg_steam_input_manifest_error_quark ())

/**
 * LrgSteamInputManifestError:
 * @LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID: a name is empty, unknown or not
 *   allowed (a stick that is not a stick)
 * @LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE: an action set or action of
 *   that name (or of the same Steam name, once made safe) already exists
 * @LRG_STEAM_INPUT_MANIFEST_ERROR_IO: writing the files failed
 *
 * Errors of #LrgSteamInputManifest.
 *
 * Since: 0.33
 */
typedef enum
{
    LRG_STEAM_INPUT_MANIFEST_ERROR_INVALID,
    LRG_STEAM_INPUT_MANIFEST_ERROR_DUPLICATE,
    LRG_STEAM_INPUT_MANIFEST_ERROR_IO
} LrgSteamInputManifestError;

/**
 * lrg_steam_input_manifest_error_quark:
 *
 * Returns: the error quark of #LrgSteamInputManifest
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
GQuark lrg_steam_input_manifest_error_quark (void);

#define LRG_TYPE_STEAM_INPUT_MANIFEST (lrg_steam_input_manifest_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSteamInputManifest, lrg_steam_input_manifest, LRG, STEAM_INPUT_MANIFEST, GObject)

/**
 * LrgSteamInputManifest:
 *
 * A game's Steam Input In-Game Actions, built from its input maps.
 *
 * Each lrg_steam_input_manifest_add_action_set() turns one #LrgInputMap
 * into an action set: every #LrgInputAction becomes a digital action
 * ("Button"), or an analog one ("AnalogTrigger") when a binding is a
 * gamepad trigger axis.  Two-dimensional actions (move, look), which input
 * maps model as four directions, are added with
 * lrg_steam_input_manifest_add_stick_action().  Titles come from the action
 * names ("move-up" is "Move Up") unless lrg_steam_input_manifest_set_title()
 * gives one.
 *
 * Steam action names may only hold letters, digits and underscores, so
 * every other character becomes an underscore
 * (lrg_steam_input_manifest_get_steam_name()); two names that become the
 * same are refused.
 *
 * Default configurations: for every controller type in
 * lrg_steam_input_manifest_get_controller_types() a "controller_mappings"
 * file is generated from the maps' gamepad bindings (face buttons, d-pad,
 * bumpers, View/Menu, triggers, stick clicks, stick directions, the stick
 * actions; on the 2015 Steam Controller the d-pad goes to the left pad and
 * the right stick to the right pad).  A configuration the developer made in
 * Steam's binding editor and dumped (steam://dumpcontrollerconfig) is
 * registered with lrg_steam_input_manifest_add_configuration(); it replaces
 * the generated one for its controller type.
 *
 * lrg_steam_input_manifest_write() writes the manifest and the generated
 * configurations into a directory; #LrgSteamInput loads it
 * (lrg_steam_input_set_manifest()).
 *
 * Since: 0.33
 */

/**
 * lrg_steam_input_manifest_new:
 * @title: (nullable): the configuration title players see in Steam's
 *   binding screen (default "Default")
 *
 * Returns: (transfer full): a new, empty #LrgSteamInputManifest
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgSteamInputManifest *
lrg_steam_input_manifest_new (const gchar *title);

/**
 * lrg_steam_input_manifest_set_description:
 * @self: an #LrgSteamInputManifest
 * @description: (nullable): the configuration description
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void
lrg_steam_input_manifest_set_description (LrgSteamInputManifest *self,
                                          const gchar           *description);

/**
 * lrg_steam_input_manifest_add_action_set:
 * @self: an #LrgSteamInputManifest
 * @set_name: the action set's name (the first set added is the one Steam
 *   starts with)
 * @title: (nullable): its title (default from @set_name)
 * @map: (transfer none): the input map whose actions it holds; a reference
 *   is kept, so actions added to the map later are written too
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the set was added
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_manifest_add_action_set (LrgSteamInputManifest  *self,
                                         const gchar            *set_name,
                                         const gchar            *title,
                                         LrgInputMap            *map,
                                         GError                **error);

/**
 * lrg_steam_input_manifest_add_stick_action:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set added before
 * @action_name: the stick action's name (not an action of the set's map)
 * @title: (nullable): its title (default from @action_name)
 * @stick: %LRG_CONTROLLER_CONTROL_LEFT_STICK or
 *   %LRG_CONTROLLER_CONTROL_RIGHT_STICK: the stick it is bound to by
 *   default, and the gamepad axes #LrgSteamInputSource reports it on
 * @mode: movement or look
 * @error: return location for a #GError
 *
 * Adds a two-dimensional action ("StickPadGyro").  In the generated
 * configurations it takes its stick (and, for look on a Steam Controller
 * or Deck, the right trackpad) instead of the map's stick directions.
 *
 * Returns: %TRUE when the action was added
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_manifest_add_stick_action (LrgSteamInputManifest   *self,
                                           const gchar             *set_name,
                                           const gchar             *action_name,
                                           const gchar             *title,
                                           LrgControllerControl     stick,
                                           LrgSteamInputStickMode   mode,
                                           GError                 **error);

/**
 * lrg_steam_input_manifest_set_title:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 * @action_name: (nullable): an action of it, or %NULL for the set itself
 * @title: the title (English) players see
 *
 * Returns: %TRUE when the set (and action) exist
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_manifest_set_title (LrgSteamInputManifest *self,
                                    const gchar           *set_name,
                                    const gchar           *action_name,
                                    const gchar           *title);

/**
 * lrg_steam_input_manifest_add_configuration:
 * @self: an #LrgSteamInputManifest
 * @controller_type: a Steam controller type string ("controller_xboxone",
 *   "controller_neptune", ...)
 * @path: the configuration file, relative to the directory the manifest is
 *   written to (or absolute)
 *
 * Registers a configuration dumped from Steam's binding editor for
 * @controller_type.  It replaces the generated one, and is the only way to
 * give a default to a controller type this class does not generate (the
 * 2026 Steam Controller's type string is not documented).  Registering a
 * type again replaces the path.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void
lrg_steam_input_manifest_add_configuration (LrgSteamInputManifest *self,
                                            const gchar           *controller_type,
                                            const gchar           *path);

/**
 * lrg_steam_input_manifest_set_generate_defaults:
 * @self: an #LrgSteamInputManifest
 * @generate: whether to generate default configurations (default %TRUE)
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void
lrg_steam_input_manifest_set_generate_defaults (LrgSteamInputManifest *self,
                                                gboolean               generate);

/**
 * lrg_steam_input_manifest_get_generate_defaults:
 * @self: an #LrgSteamInputManifest
 *
 * Returns: whether default configurations are generated
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_manifest_get_generate_defaults (LrgSteamInputManifest *self);

/**
 * lrg_steam_input_manifest_set_timestamp:
 * @self: an #LrgSteamInputManifest
 * @unix_seconds: the "Timestamp" written into generated configurations
 *   (default: the time the manifest was made)
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void
lrg_steam_input_manifest_set_timestamp (LrgSteamInputManifest *self,
                                        gint64                 unix_seconds);

/**
 * lrg_steam_input_manifest_get_set_names:
 * @self: an #LrgSteamInputManifest
 *
 * Returns: (transfer full) (array zero-terminated=1): the action sets, in
 *   the order they were added
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gchar **
lrg_steam_input_manifest_get_set_names (LrgSteamInputManifest *self);

/**
 * lrg_steam_input_manifest_get_action_names:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): the set's
 *   actions (its map's, then its stick actions), sorted by name; %NULL for
 *   an unknown set
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gchar **
lrg_steam_input_manifest_get_action_names (LrgSteamInputManifest *self,
                                           const gchar           *set_name);

/**
 * lrg_steam_input_manifest_get_action_kind:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 * @action_name: an action of it
 *
 * Returns: the action's kind, %LRG_STEAM_INPUT_ACTION_KIND_NONE when there
 *   is no such action
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgSteamInputActionKind
lrg_steam_input_manifest_get_action_kind (LrgSteamInputManifest *self,
                                          const gchar           *set_name,
                                          const gchar           *action_name);

/**
 * lrg_steam_input_manifest_get_stick:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 * @action_name: a stick action of it
 *
 * Returns: the stick a stick action is reported on
 *   (%LRG_CONTROLLER_CONTROL_LEFT_STICK or
 *   %LRG_CONTROLLER_CONTROL_RIGHT_STICK), %LRG_CONTROLLER_CONTROL_UNKNOWN
 *   for anything else
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgControllerControl
lrg_steam_input_manifest_get_stick (LrgSteamInputManifest *self,
                                    const gchar           *set_name,
                                    const gchar           *action_name);

/**
 * lrg_steam_input_manifest_get_stick_mode:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 * @action_name: a stick action of it
 *
 * Returns: the stick action's mode; %LRG_STEAM_INPUT_STICK_MODE_JOYSTICK_MOVE
 *   for anything that is not a stick action
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgSteamInputStickMode
lrg_steam_input_manifest_get_stick_mode (LrgSteamInputManifest *self,
                                         const gchar           *set_name,
                                         const gchar           *action_name);

/**
 * lrg_steam_input_manifest_get_steam_name:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 * @action_name: (nullable): an action of it, or %NULL for the set
 *
 * Returns: (transfer none) (nullable): the name Steam knows it by (letters,
 *   digits and underscores), %NULL when it does not exist
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_steam_input_manifest_get_steam_name (LrgSteamInputManifest *self,
                                         const gchar           *set_name,
                                         const gchar           *action_name);

/**
 * lrg_steam_input_manifest_get_map:
 * @self: an #LrgSteamInputManifest
 * @set_name: an action set
 *
 * Returns: (transfer none) (nullable): the set's input map
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgInputMap *
lrg_steam_input_manifest_get_map (LrgSteamInputManifest *self,
                                  const gchar           *set_name);

/**
 * lrg_steam_input_manifest_get_controller_types:
 *
 * Returns: (transfer none) (array zero-terminated=1): the controller types
 *   default configurations are generated for: controller_xboxone,
 *   controller_xbox360, controller_xboxelite, controller_ps4,
 *   controller_ps5, controller_ps5_edge, controller_switch_pro,
 *   controller_generic, controller_steamcontroller_gordon (2015) and
 *   controller_neptune (Steam Deck)
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
const gchar * const *
lrg_steam_input_manifest_get_controller_types (void);

/**
 * lrg_steam_input_manifest_to_string:
 * @self: an #LrgSteamInputManifest
 *
 * The manifest file: configurations (generated and registered), actions,
 * localization.  Generated configurations are referred to as
 * "<controller_type>.vdf" next to the manifest.
 *
 * Returns: (transfer full): the VDF text
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_steam_input_manifest_to_string (LrgSteamInputManifest *self);

/**
 * lrg_steam_input_manifest_config_to_string:
 * @self: an #LrgSteamInputManifest
 * @controller_type: one of lrg_steam_input_manifest_get_controller_types()
 *
 * The generated default configuration for @controller_type.
 *
 * Returns: (transfer full) (nullable): the VDF text, %NULL for a type that
 *   is not generated
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_steam_input_manifest_config_to_string (LrgSteamInputManifest *self,
                                           const gchar           *controller_type);

/**
 * lrg_steam_input_manifest_write:
 * @self: an #LrgSteamInputManifest
 * @directory: the directory to write into (made when missing)
 * @error: return location for a #GError
 *
 * Writes %LRG_STEAM_INPUT_MANIFEST_FILE_NAME and, when generating defaults,
 * one "<controller_type>.vdf" per generated type without a registered
 * configuration.
 *
 * Returns: (transfer full) (nullable): the manifest's absolute path, %NULL
 *   on error
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_steam_input_manifest_write (LrgSteamInputManifest  *self,
                                const gchar            *directory,
                                GError                **error);

G_END_DECLS

#endif /* LRG_STEAM_INPUT_MANIFEST_H */
