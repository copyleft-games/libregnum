/* lrg-steam-input-source.h - Steam Input actions as an LrgInput
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Reports the state of Steam Input's In-Game Actions as the bindings the
 * game's LrgInputMaps already have, so the input maps work unchanged under
 * Steam with whatever the player bound in Steam's configurator.
 */

#ifndef LRG_STEAM_INPUT_SOURCE_H
#define LRG_STEAM_INPUT_SOURCE_H

#include <glib-object.h>
#include "../lrg-version.h"
#include "../input/lrg-input.h"
#include "lrg-steam-input.h"

G_BEGIN_DECLS

#define LRG_TYPE_STEAM_INPUT_SOURCE (lrg_steam_input_source_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSteamInputSource, lrg_steam_input_source, LRG, STEAM_INPUT_SOURCE, LrgInput)

/**
 * LrgSteamInputSource:
 *
 * An #LrgInput fed by Steam Input's actions.  Every lrg_input_poll() reads
 * each action of the #LrgSteamInput's manifest for gamepads 0-3, then
 * reports it the way the game's input map would see it:
 *
 * - a digital action that is down reports every binding of the map's
 *   action as held: its gamepad buttons (on the pad Steam read it from),
 *   its keys and mouse buttons, and its stick directions as that axis
 *   pushed all the way;
 * - an analog trigger action reports its trigger axis (-1.0 released to
 *   1.0 pulled, raylib's convention);
 * - a stick action in "joystick_move" mode reports its stick's two axes
 *   (raylib's convention, down positive); in "absolute_mouse" mode it
 *   reports the mouse delta instead.
 *
 * So an action "jump" bound to Space and the A button is down in the map
 * whenever the Steam action "jump" is, whatever button the player gave it
 * in Steam.  Put the source in the #LrgInputManager next to the others.
 *
 * Without Steam Input running, nothing comes from Steam;
 * lrg_steam_input_source_set_action() sets action states by hand (tests,
 * replays), and they apply from the next poll.
 *
 * Since: 0.33
 */

/**
 * lrg_steam_input_source_new:
 * @steam_input: the #LrgSteamInput whose manifest and actions to read
 *
 * Returns: (transfer full): a new #LrgSteamInputSource
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgInput *
lrg_steam_input_source_new (LrgSteamInput *steam_input);

/**
 * lrg_steam_input_source_set_action:
 * @self: an #LrgSteamInputSource
 * @gamepad: the gamepad index (0-3)
 * @set_name: an action set of the manifest
 * @action_name: an action of it
 * @down: for a digital action, whether it is held
 * @x: for an analog action, its x value (see
 *   lrg_steam_input_get_analog_action())
 * @y: for a stick action, its y value, up positive
 *
 * Sets an action's state by hand.  While Steam Input runs with a loaded
 * manifest, the next poll replaces it with Steam's.
 *
 * Returns: %TRUE when the action exists in the manifest
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_steam_input_source_set_action (LrgSteamInputSource *self,
                                   gint                 gamepad,
                                   const gchar         *set_name,
                                   const gchar         *action_name,
                                   gboolean             down,
                                   gfloat               x,
                                   gfloat               y);

/**
 * lrg_steam_input_source_clear:
 * @self: an #LrgSteamInputSource
 *
 * Releases every action set by hand (from the next poll).
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void
lrg_steam_input_source_clear (LrgSteamInputSource *self);

G_END_DECLS

#endif /* LRG_STEAM_INPUT_SOURCE_H */
