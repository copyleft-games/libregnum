/* lrg-cutscene-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCutsceneComponent: starts an #LrgCutscene from a place in the level.
 *
 * On an entity that also has an #LrgTriggerComponent the cutscene starts
 * when something enters it; with #LrgCutsceneComponent:autoplay it starts
 * with the level; or a script calls lrg_cutscene_component_play().  It is
 * played by the world's #LrgCutsceneDirector, which the game makes and
 * updates.  Registry name: "cutscene".
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-cutscene.h"

G_BEGIN_DECLS

#define LRG_TYPE_CUTSCENE_COMPONENT (lrg_cutscene_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCutsceneComponent, lrg_cutscene_component, LRG, CUTSCENE_COMPONENT, LrgComponent)

/**
 * lrg_cutscene_component_new:
 *
 * Creates a component without a cutscene that plays once, when its
 * entity's trigger is entered.
 *
 * Returns: (transfer full): a new #LrgCutsceneComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutsceneComponent * lrg_cutscene_component_new (void);

/**
 * lrg_cutscene_component_get_cutscene:
 * @self: an #LrgCutsceneComponent
 *
 * The cutscene, loaded from #LrgCutsceneComponent:cutscene-path when
 * needed.
 *
 * Returns: (transfer none) (nullable): the cutscene
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutscene * lrg_cutscene_component_get_cutscene (LrgCutsceneComponent *self);

/**
 * lrg_cutscene_component_set_cutscene:
 * @self: an #LrgCutsceneComponent
 * @cutscene: (nullable): the cutscene to play
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_component_set_cutscene (LrgCutsceneComponent *self,
                                          LrgCutscene          *cutscene);

/**
 * lrg_cutscene_component_play:
 * @self: an #LrgCutsceneComponent
 *
 * Plays the cutscene now, whether it was played before or not.
 *
 * Returns: the number of the performance, 0 when it does not play
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cutscene_component_play (LrgCutsceneComponent *self);

G_END_DECLS
