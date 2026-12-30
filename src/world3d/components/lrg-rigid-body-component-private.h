/* lrg-rigid-body-component-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-rigid-body-component.h"

G_BEGIN_DECLS

/* Friction and bounce that somebody typed in, NAN where nobody did. */
G_GNUC_INTERNAL void _lrg_rigid_body_component_get_typed (LrgRigidBodyComponent *self,
                                                          gfloat                *out_friction,
                                                          gfloat                *out_restitution);

/* It is drawn this far from where it is (m in the world, and a turn on top of its own), while
 * something that was put right is not to be seen to jump.  The body itself does not move.
 * NULL: no more. */
G_GNUC_INTERNAL void _lrg_rigid_body_component_set_aside (LrgRigidBodyComponent *self,
                                                          const gfloat          *offset,
                                                          const gfloat          *turn);

G_END_DECLS
