/* lrg-firearm-component.h - a gun in a level
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-firearm.h"

G_BEGIN_DECLS

/**
 * LRG_FIREARM_SYSTEM_TRAJECTORY:
 *
 * The switch for bullets that take their time, fall and drift.  Off: they fly straight and
 * are there at once.  Off until it is asked for.
 *
 * Since: 0.52
 */
#define LRG_FIREARM_SYSTEM_TRAJECTORY "trajectory"

/**
 * LRG_FIREARM_SYSTEM_BARREL_HEAT:
 *
 * The switch for barrels that get hot.  Off: they stay cold.  Off until it is asked for.
 *
 * Since: 0.52
 */
#define LRG_FIREARM_SYSTEM_BARREL_HEAT "barrel-heat"

/**
 * LRG_FIREARM_SYSTEM_FOULING:
 *
 * The switch for guns that get dirty, wear and jam by it.  Off: they stay clean.  Off until
 * it is asked for.
 *
 * Since: 0.52
 */
#define LRG_FIREARM_SYSTEM_FOULING "fouling"

#define LRG_TYPE_FIREARM_COMPONENT (lrg_firearm_component_get_type ())

/**
 * LrgFirearmComponent:
 *
 * `firearm3d` in levels: a gun whose parts move as its action does.  Its entity is the gun,
 * which looks along its forward axis (-Z).  Somewhere below it is an entity with an
 * `air-gun3d`: that is the muzzle, and from there on a shot is what it has always been,
 * with its sound, flash, holes, wounds and ricochets.  This component says when it fires and
 * how fast, throws the cases out, and lets it jam.
 *
 * Entities below it that are called `Chamber` (the breech face) and `Port` (where cases come
 * out) say where these are; the parts that the file of the gun names are moved.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFirearmComponent, lrg_firearm_component, LRG, FIREARM_COMPONENT, LrgComponent)

/**
 * lrg_firearm_component_new:
 * @firearm: (nullable): the name of a gun, as for lrg_firearm_find()
 *
 * Returns: (transfer full): a new #LrgFirearmComponent
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearmComponent * lrg_firearm_component_new (const gchar *firearm);

/**
 * lrg_firearm_component_get_firearm:
 * @self: an #LrgFirearmComponent
 *
 * Returns: (transfer none) (nullable): what kind of gun it is
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearm * lrg_firearm_component_get_firearm (LrgFirearmComponent *self);

/**
 * lrg_firearm_component_get_action:
 * @self: an #LrgFirearmComponent
 *
 * Returns: (transfer none) (nullable): its moving parts; tell hands with lrg_action_do(),
 *   load special cartridges with lrg_action_load()
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgAction * lrg_firearm_component_get_action (LrgFirearmComponent *self);

/**
 * lrg_firearm_component_set_trigger:
 * @self: an #LrgFirearmComponent
 * @pulled: whether a finger pulls it; the property `trigger`
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_component_set_trigger (LrgFirearmComponent *self,
                                        gboolean             pulled);

/**
 * lrg_firearm_component_get_heat:
 * @self: an #LrgFirearmComponent
 * @out: (out caller-allocates): how hot its barrel is
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_component_get_heat (LrgFirearmComponent *self,
                                     LrgBarrelHeat       *out);

/**
 * lrg_firearm_component_set_heat:
 * @self: an #LrgFirearmComponent
 * @heat: how hot its barrel is
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_component_set_heat (LrgFirearmComponent *self,
                                     const LrgBarrelHeat *heat);

/**
 * lrg_firearm_component_get_dirt:
 * @self: an #LrgFirearmComponent
 * @out: (out caller-allocates): how dirty it is
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_component_get_dirt (LrgFirearmComponent *self,
                                     LrgFirearmDirt      *out);

/**
 * lrg_firearm_component_set_dirt:
 * @self: an #LrgFirearmComponent
 * @dirt: how dirty it is: sand that it fell into, water, or none after cleaning
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_firearm_component_set_dirt (LrgFirearmComponent  *self,
                                     const LrgFirearmDirt *dirt);

/**
 * lrg_firearm_component_clean:
 * @self: an #LrgFirearmComponent
 * @seconds: how long that takes, from 1 on
 *
 * Takes it apart, cleans and oils it, and puts it together again: what helps when it is so
 * dirty that no hand moves it any more.  The parts of the model that the file of the gun
 * gives a `strip` lie beside it meanwhile.  It does not fire until it is whole.  Then
 * nothing is in the chamber, the cartridges are back in the magazine, and `handled` tells.
 *
 * Returns: %FALSE while it is already being cleaned, or when it is no gun
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_firearm_component_clean (LrgFirearmComponent *self,
                                      gdouble              seconds);

/**
 * lrg_firearm_component_get_n_flying:
 * @self: an #LrgFirearmComponent
 *
 * Returns: how many of its bullets, and pieces of them, are in the air
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
guint lrg_firearm_component_get_n_flying (LrgFirearmComponent *self);

/**
 * lrg_firearm_component_get_flying:
 * @self: an #LrgFirearmComponent
 * @index: which
 * @out: (out caller-allocates): where it is
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_firearm_component_get_flying (LrgFirearmComponent *self,
                                           guint                index,
                                           LrgTrajectory       *out);

G_END_DECLS
