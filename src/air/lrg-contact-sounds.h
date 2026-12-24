/* lrg-contact-sounds.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgContactSounds: every new contact of a physics world as the sound it
 * makes; LrgAirContactsComponent: the same for a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-impact.h"
#include "lrg-air-sound-bus.h"

G_BEGIN_DECLS

#define LRG_TYPE_CONTACT_SOUNDS (lrg_contact_sounds_get_type ())

/**
 * LrgContactSounds:
 *
 * Listens to the new contacts of an #LrgDynamicsWorld and hands an
 * #LrgAirPulse of each to an #LrgAirSoundBus: the lighter body hits the
 * other one, with its mass and size and the speed at which they met.
 *
 * What a body is made of is, in this order: what
 * lrg_contact_sounds_set_body() said; the `air-surface3d` component of its
 * entity or one above; the #LrgDestructionMaterial of what it is part of;
 * the name of its entity; concrete.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgContactSounds, lrg_contact_sounds, LRG, CONTACT_SOUNDS, GObject)

/**
 * lrg_contact_sounds_new:
 * @dynamics: the physics
 * @bus: where the sounds go
 *
 * Returns: (transfer full): listening until it is freed
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgContactSounds * lrg_contact_sounds_new (LrgDynamicsWorld *dynamics,
                                           LrgAirSoundBus   *bus);

/**
 * lrg_contact_sounds_get:
 * @world: a level
 *
 * Returns: (transfer none): the contact sounds of @world, on its bus and its
 *   clock, made when first asked for
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgContactSounds * lrg_contact_sounds_get (LrgWorld3D *world);

/**
 * lrg_contact_sounds_set_body:
 * @self: an #LrgContactSounds
 * @body_id: a body
 * @as: (nullable): what it is: shape, material and sizes; mass, surface,
 *   speed and seed are not read.  %NULL to find out again
 *
 * Says what a body is.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_contact_sounds_set_body (LrgContactSounds *self,
                                  guint             body_id,
                                  const LrgImpact  *as);

/**
 * lrg_contact_sounds_set_time:
 * @self: an #LrgContactSounds
 * @time: the clock at the beginning of the next step, in s
 *
 * For worlds without an #LrgWorld3D: contacts of the next step are timed
 * from here.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_contact_sounds_set_time (LrgContactSounds *self,
                                  gdouble           time);

/**
 * lrg_contact_sounds_set_limits:
 * @self: an #LrgContactSounds
 * @min_speed: contacts slower than this make no sound (0.25 m/s at first)
 * @max_per_step: at most so many sounds in a step (8 at first), fewer when
 *   they ring for long
 *
 * Keeps piles of rubble cheap.  The strongest are made; the others give them
 * their energy, so that nothing is missing.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_contact_sounds_set_limits (LrgContactSounds *self,
                                    gdouble           min_speed,
                                    guint             max_per_step);

/**
 * lrg_contact_sounds_flush:
 * @self: an #LrgContactSounds
 *
 * Hands on the contacts of the last step.  With an #LrgWorld3D it happens by
 * itself after each frame's steps.
 *
 * Returns: how many sounds were made
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
guint lrg_contact_sounds_flush (LrgContactSounds *self);

#define LRG_TYPE_AIR_CONTACTS_COMPONENT (lrg_air_contacts_component_get_type ())

/**
 * LrgAirContactsComponent:
 *
 * `air-contacts3d` in levels: things that touch are heard.  One anywhere in a
 * level is enough.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirContactsComponent, lrg_air_contacts_component, LRG, AIR_CONTACTS_COMPONENT, LrgComponent)

/**
 * lrg_air_contacts_component_new:
 *
 * Returns: (transfer full): a new #LrgAirContactsComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirContactsComponent * lrg_air_contacts_component_new (void);

G_END_DECLS
