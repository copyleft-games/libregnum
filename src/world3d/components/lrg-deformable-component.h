/* lrg-deformable-component.h - A 3D entity that dents
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDeformableComponent ("deformable3d") makes its entity an
 * LrgDeformableMesh in the world's destruction world: a subdivided box of
 * its cube mesh renderer's size that dents where it is hit, drawn in
 * place of the mesh renderer. With a rigid body component on the entity
 * (a car) the mesh follows that body and refits its collision shape.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ecs/lrg-component.h"
#include "../../destruction/lrg-deformable-mesh.h"

G_BEGIN_DECLS

#define LRG_TYPE_DEFORMABLE_COMPONENT (lrg_deformable_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDeformableComponent, lrg_deformable_component, LRG, DEFORMABLE_COMPONENT, LrgComponent)

/**
 * lrg_deformable_component_new:
 *
 * Creates the component: material "metal", 8 subdivisions.
 *
 * Returns: (transfer full): a new #LrgDeformableComponent
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDeformableComponent * lrg_deformable_component_new (void);

/**
 * lrg_deformable_component_join:
 * @self: an #LrgDeformableComponent on an entity in a world
 * @error: (nullable): return location for an error
 *
 * Builds the deformable mesh from the entity's cube and adds it to the
 * world's destruction world (the first fixed update does this).
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_deformable_component_join (LrgDeformableComponent  *self,
                                        GError                 **error);

/**
 * lrg_deformable_component_get_deformable:
 * @self: an #LrgDeformableComponent
 *
 * Returns: (transfer none) (nullable): the deformable mesh once joined
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDeformableMesh * lrg_deformable_component_get_deformable (LrgDeformableComponent *self);

G_END_DECLS
