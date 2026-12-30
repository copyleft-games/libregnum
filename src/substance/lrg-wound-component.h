/* lrg-wound-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody in a level who can be wounded (`wound3d`, beside a `person3d`), and what
 * holds for all of the level (`wounds3d`).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-anatomy.h"
#include "lrg-bleeding.h"
#include "lrg-blood.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

#define LRG_TYPE_WOUND_COMPONENT (lrg_wound_component_get_type ())

/**
 * LrgWoundComponent:
 *
 * `wound3d` in levels.  It does nothing until the part "wounds" of the material system is
 * on for this person (#LrgSubstanceParts), and "bleeding" for blood.  It has the finer
 * choices and limits of #LrgWoundSettings as properties of its own.  Bullets of `air-gun3d` find it; lrg_wound_component_strike() is for
 * others.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWoundComponent, lrg_wound_component, LRG, WOUND_COMPONENT, LrgComponent)

/**
 * lrg_wound_component_new:
 *
 * Returns: (transfer full): a `wound3d`
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundComponent * lrg_wound_component_new (void);

/**
 * lrg_wound_component_strike:
 * @self: an #LrgWoundComponent
 * @from: (array fixed-size=3): where the bullet is, in the world
 * @direction: (array fixed-size=3): where it flies
 * @load: the bullet; afterwards, in place, what is left of it, with a speed of 0 when it
 *   stayed
 *
 * Sends a bullet through this person.
 *
 * Returns: how many ways in there are; 0 for a miss, or while wounds are off
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_wound_component_strike (LrgWoundComponent *self,
                                  const gfloat      *from,
                                  const gfloat      *direction,
                                  LrgLoad           *load);

/**
 * lrg_wound_component_add_track:
 * @self: an #LrgWoundComponent
 * @track: how somebody was hit
 * @seed: for the drops of the hit
 *
 * What a host tells: this player makes of it what he sees himself.  Also for wounds a
 * game makes in another way.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_component_add_track (LrgWoundComponent   *self,
                                    const LrgWoundTrack *track,
                                    guint32              seed);

/**
 * lrg_wound_component_injure:
 * @self: an #LrgWoundComponent
 * @region: where: "head", "chest", "thigh.L"
 * @severity: how bad, 0 to 1
 * @seed: for the looks
 *
 * A blow: lrg_anatomy_injure() of this person, handed to lrg_wound_component_add_track(), so
 * `hit` is told as of a bullet.  A #LrgMotorVehicleComponent does this by itself for those
 * who sit in it, with #LrgMotorVehicleComponent:injuries.
 *
 * Returns: %FALSE while wounds are off, or when there is no such region
 *
 * Since: 0.50.1
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_component_injure (LrgWoundComponent *self,
                                     const gchar       *region,
                                     gdouble            severity,
                                     guint32            seed);

/**
 * lrg_wound_component_hold:
 * @self: an #LrgWoundComponent
 * @hand: a hand of the rig: "hand.L" or "hand.R"
 * @wound: the number of the wound it is pressed on, -1 to let go
 * @pressure: Pa: a hand some 10000 to 20000
 *
 * Sends the hand of the person there.  From when it is there it holds against the blood,
 * as lrg_bleeding_press() does, weaker as strength goes; and what comes onto the palm
 * leaves a print on the next wall, table or floor that it touches.
 *
 * Returns: %FALSE when there is no such hand or wound
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_component_hold (LrgWoundComponent *self,
                                   const gchar       *hand,
                                   gint               wound,
                                   gdouble            pressure);

/**
 * lrg_wound_component_wet:
 * @self: an #LrgWoundComponent
 * @garment: a number of the outfit
 * @share: how full of water it is, 0 to 1
 *
 * For clothes that are wet before anybody is hit: blood finds less room in them, goes
 * further and drips sooner.  They dry by the air of the level.  Rain wets them by itself.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_component_wet (LrgWoundComponent *self,
                              guint              garment,
                              gdouble            share);

/**
 * lrg_wound_component_get_bleeding:
 * @self: an #LrgWoundComponent
 *
 * Returns: (transfer none): the blood of this person: pressure, stage, each wound
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgBleeding * lrg_wound_component_get_bleeding (LrgWoundComponent *self);

/**
 * lrg_wound_component_get_anatomy:
 * @self: an #LrgWoundComponent
 *
 * Returns: (transfer none): the body
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAnatomy * lrg_wound_component_get_anatomy (LrgWoundComponent *self);

/**
 * lrg_wound_component_get_outfit:
 * @self: an #LrgWoundComponent
 *
 * Returns: (transfer none): what is worn
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgOutfit * lrg_wound_component_get_outfit (LrgWoundComponent *self);

/**
 * lrg_wound_component_set_outfit:
 * @self: an #LrgWoundComponent
 * @outfit: (nullable): what is worn
 *
 * Clothes that were soaked go with the old one.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_component_set_outfit (LrgWoundComponent *self,
                                     LrgOutfit         *outfit);

/**
 * lrg_wound_component_get_settings:
 * @self: an #LrgWoundComponent
 *
 * Returns: (transfer none): what is said for this person alone
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundSettings * lrg_wound_component_get_settings (LrgWoundComponent *self);

typedef struct _LrgWoundLedger LrgWoundLedger;

/**
 * LrgWoundLedger:
 * @lost: kg of blood that left the vessels
 * @inside: kg that stayed under the skin or in chest and belly
 * @clothes: kg in what is worn, water and all
 * @skin: kg on the skin, drops and film
 * @air: kg of drops that fall
 * @floor: kg on floors, from this person and all others of the level
 * @dried: kg of water that went into the air
 * @unseen: kg that a switch keeps from being shown, that landed on nothing, or that was
 *   wiped away
 *
 * Where the blood is.
 *
 * Since: 0.38
 */
struct _LrgWoundLedger
{
	gdouble lost;
	gdouble inside;
	gdouble clothes;
	gdouble skin;
	gdouble air;
	gdouble floor;
	gdouble dried;
	gdouble unseen;
};

/**
 * lrg_wound_component_get_ledger:
 * @self: an #LrgWoundComponent
 * @ledger: (out caller-allocates): where the blood is
 *
 * With one person in the level @lost is the sum of all others, times the factor
 * of "wounds" (and a quarter of it at the level "little").
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_wound_component_get_ledger (LrgWoundComponent *self,
                                     LrgWoundLedger    *ledger);

/**
 * lrg_wound_component_save:
 * @self: an #LrgWoundComponent
 *
 * Returns: (transfer full): wounds, blood and stained clothes, for a save or a player
 *   who joins
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_wound_component_save (LrgWoundComponent *self);

/**
 * lrg_wound_component_load:
 * @self: an #LrgWoundComponent
 * @bytes: from lrg_wound_component_save()
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE when it makes no sense
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_component_load (LrgWoundComponent  *self,
                                   GBytes             *bytes,
                                   GError            **error);

#define LRG_TYPE_WOUND_LEVEL_COMPONENT (lrg_wound_level_component_get_type ())

/**
 * LrgWoundLevelComponent:
 *
 * `wounds3d` in levels: the finer choices and limits of #LrgWoundSettings for all of the
 * level, and what its floors are made of.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWoundLevelComponent, lrg_wound_level_component, LRG, WOUND_LEVEL_COMPONENT, LrgComponent)

/**
 * lrg_wound_level_component_new:
 *
 * Returns: (transfer full): a `wounds3d`
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundLevelComponent * lrg_wound_level_component_new (void);

/**
 * lrg_wound_level_component_get_settings:
 * @self: an #LrgWoundLevelComponent
 *
 * Returns: (transfer none): what is said for the level
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgWoundSettings * lrg_wound_level_component_get_settings (LrgWoundLevelComponent *self);

/**
 * lrg_wound_level_component_get_n_floors:
 * @self: an #LrgWoundLevelComponent
 *
 * Returns: how many floors and walls have blood on them
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_wound_level_component_get_n_floors (LrgWoundLevelComponent *self);

/**
 * lrg_wound_level_component_get_floor:
 * @self: an #LrgWoundLevelComponent
 * @floor: a number
 *
 * Returns: (transfer none) (nullable): what lies on it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgBloodFloor * lrg_wound_level_component_get_floor (LrgWoundLevelComponent *self,
                                                     guint                   floor);

/**
 * lrg_wound_level_component_save:
 * @self: an #LrgWoundLevelComponent
 *
 * Returns: (transfer full): what lies on the floors
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_wound_level_component_save (LrgWoundLevelComponent *self);

/**
 * lrg_wound_level_component_load:
 * @self: an #LrgWoundLevelComponent
 * @bytes: from lrg_wound_level_component_save()
 * @error: (nullable): return location for an error
 *
 * Returns: %FALSE when they are not that
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wound_level_component_load (LrgWoundLevelComponent  *self,
                                         GBytes                  *bytes,
                                         GError                 **error);

G_END_DECLS
