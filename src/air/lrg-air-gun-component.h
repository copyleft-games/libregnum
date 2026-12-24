/* lrg-air-gun-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGunComponent: a gun on an entity: one call fires it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-shot-profile.h"
#include "lrg-impact.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_GUN_COMPONENT (lrg_air_gun_component_get_type ())

/**
 * LrgAirGunComponent:
 *
 * `air-gun3d` in levels.  Its entity is the muzzle and fires along its
 * forward axis (-Z).  Each shot is a muzzle blast, a crack, the action, a
 * flash, a casing that falls as a body of the level's physics, and a bullet
 * that hits what is in its way: the sound of that, a ricochet, damage to
 * destructibles and a push on bodies.  Sounds go to the #LrgAirSoundBus of
 * the level; shots of a burst are timed to the sample, whatever the frame
 * rate.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirGunComponent, lrg_air_gun_component, LRG, AIR_GUN_COMPONENT, LrgComponent)

/**
 * lrg_air_gun_component_new:
 * @profile: (nullable): a preset of #LrgShotProfile, or %NULL for a 9 mm
 *   pistol
 *
 * Returns: (transfer full): a new #LrgAirGunComponent, its magazine full
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGunComponent * lrg_air_gun_component_new (const gchar *profile);

/**
 * lrg_air_gun_component_get_shot_profile:
 * @self: an #LrgAirGunComponent
 *
 * Returns: (transfer none): what it fires
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgShotProfile * lrg_air_gun_component_get_shot_profile (LrgAirGunComponent *self);

/**
 * lrg_air_gun_component_set_shot_profile:
 * @self: an #LrgAirGunComponent
 * @profile: a profile, a preset or of the game's own
 *
 * Changes what it fires and fills the magazine.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gun_component_set_shot_profile (LrgAirGunComponent *self,
                                             LrgShotProfile     *profile);

/**
 * lrg_air_gun_component_fire:
 * @self: an #LrgAirGunComponent
 * @shots: how many; 0 to go on until lrg_air_gun_component_release() or the
 *   magazine is empty
 * @interval: seconds between them; 0 for as fast as the weapon can
 *
 * Fires, the first shot at the next fixed step.
 *
 * Returns: %FALSE when the magazine is empty
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gun_component_fire (LrgAirGunComponent *self,
                                     guint               shots,
                                     gdouble             interval);

/**
 * lrg_air_gun_component_release:
 * @self: an #LrgAirGunComponent
 *
 * Lets go of the trigger.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gun_component_release (LrgAirGunComponent *self);

/**
 * lrg_air_gun_component_reload:
 * @self: an #LrgAirGunComponent
 *
 * Fills the magazine.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gun_component_reload (LrgAirGunComponent *self);

/**
 * lrg_air_gun_component_get_rounds:
 * @self: an #LrgAirGunComponent
 *
 * Returns: the rounds left
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_gun_component_get_rounds (LrgAirGunComponent *self);

G_END_DECLS
