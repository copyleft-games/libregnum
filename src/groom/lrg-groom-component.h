/* lrg-groom-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomComponent - draws an LrgGroomCoat on an entity in real time: a
 * finer or coarser form by distance, and moved by wind and by the entity's
 * own motion.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "../graphics/lrg-material.h"
#include "lrg-groom-coat.h"
#include "lrg-groom-motion.h"

G_BEGIN_DECLS

#define LRG_TYPE_GROOM_COMPONENT (lrg_groom_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomComponent, lrg_groom_component, LRG, GROOM_COMPONENT, LrgComponent)

/**
 * lrg_groom_component_new:
 * @coat: (nullable): the coat to draw
 *
 * Creates a component that draws @coat in the entity's space.  The body
 * itself is drawn by a component of its own.
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomComponent * lrg_groom_component_new (LrgGroomCoat *coat);

/**
 * lrg_groom_component_get_coat:
 * @self: an #LrgGroomComponent
 *
 * Returns: (transfer none) (nullable): the coat
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_groom_component_get_coat (LrgGroomComponent *self);

/**
 * lrg_groom_component_set_coat:
 * @self: an #LrgGroomComponent
 * @coat: (nullable): the coat to draw
 *
 * Replaces the coat.  Its meshes are built and uploaded when first drawn;
 * a coat posed every frame is for offline use.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_set_coat (LrgGroomComponent *self,
                                   LrgGroomCoat      *coat);

/**
 * lrg_groom_component_set_wind:
 * @self: an #LrgGroomComponent
 * @x: wind along world X; a length of 1 moves a tip sideways by 0.7 of
 *   its strand's length
 * @y: along world Y
 * @z: along world Z
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_set_wind (LrgGroomComponent *self,
                                   gfloat             x,
                                   gfloat             y,
                                   gfloat             z);

/**
 * lrg_groom_component_get_wind:
 * @self: an #LrgGroomComponent
 * @out: (out caller-allocates) (array fixed-size=3): the wind set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_get_wind (LrgGroomComponent *self,
                                   gfloat            *out);

/**
 * lrg_groom_component_get_sway:
 * @self: an #LrgGroomComponent
 * @out: (out caller-allocates) (array fixed-size=3): what bends the coat
 *   now, in world space
 *
 * Gets the sum of the wind and the lag behind the entity's motion, after
 * the spring that smooths both.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_get_sway (LrgGroomComponent *self,
                                   gfloat            *out);

/**
 * lrg_groom_component_set_water:
 * @self: an #LrgGroomComponent
 * @water: (nullable): where the coat is wet, on the skin it grew on; %NULL for a coat
 *   that knows no water
 *
 * Draws the coat as wet as it is: darker, shining, in locks, lying down.  Only the
 * strands of spots that look different are made anew and sent to the card.  Whoever
 * made @water lets its time pass.  A `coat-water3d` beside it does both.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_set_water (LrgGroomComponent *self,
                                    LrgCoatWater      *water);

/**
 * lrg_groom_component_get_water:
 * @self: an #LrgGroomComponent
 *
 * Returns: (transfer none) (nullable): where the coat is wet
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgCoatWater * lrg_groom_component_get_water (LrgGroomComponent *self);

/**
 * lrg_groom_component_set_motion:
 * @self: an #LrgGroomComponent
 * @motion: (nullable): guides of the coat this draws, %NULL for the sway
 *
 * Hair that swings, by guides made by hand, with colliders for shoulders for example.
 * Where the part `strands` is on the component makes some by itself.  Either way it steps
 * them, and what is further away than #LrgGroomComponent:motion-distance sways.
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_set_motion (LrgGroomComponent *self,
                                     LrgGroomMotion    *motion);

/**
 * lrg_groom_component_get_motion:
 * @self: an #LrgGroomComponent
 *
 * Returns: (transfer none) (nullable): what moves its hair
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
LrgGroomMotion * lrg_groom_component_get_motion (LrgGroomComponent *self);

/**
 * lrg_groom_component_set_patch:
 * @self: an #LrgGroomComponent
 * @coat: the same strands as those of its coat, changed near @center
 * @center: (array fixed-size=3): where on the skin
 * @radius: how far from there the roots of what changed are
 *
 * Takes over another coat of which only a patch is different, for shears and combs that
 * work while the game runs, and sends no more than that patch to the card.  The first
 * time the whole coat is laid out for it.
 *
 * Returns: %FALSE when @coat does not have the same layers and strands; then nothing is
 *   changed, and lrg_groom_component_set_coat() is what is needed
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_component_set_patch (LrgGroomComponent *self,
                                        LrgGroomCoat      *coat,
                                        const gfloat      *center,
                                        gfloat             radius);

/**
 * lrg_groom_component_get_sent:
 * @self: an #LrgGroomComponent
 * @whole: (out) (optional): bytes the whole coat takes there, in the details drawn so far
 *
 * Returns: bytes sent to the card since the last time this was asked, for what changed
 *
 * Since: 0.45
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_groom_component_get_sent (LrgGroomComponent *self,
                                    gsize             *whole);

/**
 * lrg_groom_component_select_detail:
 * @self: an #LrgGroomComponent
 * @distance: distance from the eye to the entity
 *
 * Returns: the detail drawn at @distance: that of
 *   #LrgGroomComponent:best-detail up close, coarser beyond
 *   #LrgGroomComponent:card-distance and
 *   #LrgGroomComponent:simple-distance
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomDetail lrg_groom_component_select_detail (LrgGroomComponent *self,
                                                  gfloat             distance);

/**
 * lrg_groom_component_set_layer_material:
 * @self: an #LrgGroomComponent
 * @layer: a layer of the coat
 * @material: (nullable): what to draw it with, in every detail; %NULL for
 *   the coat's own material
 *
 * A material for a card needs the coat's texture and a cutout blend mode.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_component_set_layer_material (LrgGroomComponent *self,
                                             guint              layer,
                                             LrgMaterial       *material);

G_END_DECLS
