/* lrg-collider-component3d-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-collider-component3d.h"

G_BEGIN_DECLS

/* Rebuilds with a shape that is made already, for a mesh or convex collider
 * of an entity scaled by @scale; it is used until the next change. */
G_GNUC_INTERNAL void _lrg_collider_component3d_rebuild_with (LrgColliderComponent3D *self,
                                                             LrgPhysicsShape        *shape,
                                                             const gfloat           *scale);

G_END_DECLS
