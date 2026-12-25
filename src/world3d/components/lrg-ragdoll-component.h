/* lrg-ragdoll-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRagdollComponent ("ragdoll3d"): a body that falls as a body does, in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ecs/lrg-component.h"
#include "../../physics/lrg-ragdoll.h"

G_BEGIN_DECLS

#define LRG_TYPE_RAGDOLL_COMPONENT (lrg_ragdoll_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRagdollComponent, lrg_ragdoll_component, LRG, RAGDOLL_COMPONENT, LrgComponent)

/**
 * lrg_ragdoll_component_new:
 *
 * It takes the skeleton of the #LrgSkinnedModelComponent beside it, or that of a glTF
 * file (#LrgRagdollComponent:skeleton-path), and the parts of a physics asset
 * (#LrgRagdollComponent:asset-path) or, without one, parts made from the skeleton.  It
 * is limp while #LrgRagdollComponent:limp is set.
 *
 * With weight on for its entity (see #LrgWeightSettings) each part has the share of the
 * person's weight that part of a body has; without it the masses of the asset count.
 *
 * Returns: (transfer full): a new #LrgRagdollComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgRagdollComponent * lrg_ragdoll_component_new (void);

/**
 * lrg_ragdoll_component_get_ragdoll:
 * @self: an #LrgRagdollComponent
 *
 * Returns: (transfer none) (nullable): what falls, %NULL while it is not limp
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgRagdoll * lrg_ragdoll_component_get_ragdoll (LrgRagdollComponent *self);

G_END_DECLS
