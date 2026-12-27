/* lrg-vr-head-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVRHeadComponent (`vr-head`): an entity that is where the player's head is.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../../ecs/lrg-component.h"
#include "../../vr/lrg-vr-service.h"

G_BEGIN_DECLS

#define LRG_TYPE_VR_HEAD_COMPONENT (lrg_vr_head_component_get_type ())

/**
 * LrgVRHeadComponent:
 *
 * Moves its entity with the headset, in every frame.  The entity is a child of the
 * one that stands for the floor of the player's room: where that goes, the player is
 * taken.  With an `audio-listener` beside it the player hears from there, and
 * turning the head turns the world and not the sound.
 *
 * Without a headset the entity stays as the level has it.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVRHeadComponent, lrg_vr_head_component, LRG, VR_HEAD_COMPONENT, LrgComponent)

/**
 * lrg_vr_head_component_new:
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgVRHeadComponent *lrg_vr_head_component_new         (void);

/**
 * lrg_vr_head_component_set_service:
 * @self: an #LrgVRHeadComponent
 * @service: (nullable): the headset, or %NULL for lrg_vr_service_get_default()
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void                lrg_vr_head_component_set_service (LrgVRHeadComponent *self,
                                                       LrgVRService       *service);

/**
 * lrg_vr_head_component_get_service:
 * @self: an #LrgVRHeadComponent
 *
 * Returns: (transfer none) (nullable): what was set
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgVRService       *lrg_vr_head_component_get_service (LrgVRHeadComponent *self);

G_END_DECLS
