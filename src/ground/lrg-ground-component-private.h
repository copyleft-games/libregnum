/* lrg-ground-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ground-component.h"

G_BEGIN_DECLS

/* Whether @body goes through the bodies of the ground: what cuts into soil must not stand
 * on top of it. */
G_GNUC_INTERNAL void  _lrg_ground_component_let_through    (LrgGroundComponent *self,
                                                            guint               body,
                                                            gboolean            through);
/* The first of its bodies, %LRG_PHYSICS_NO_BODY for none.  Another one: they were made anew. */
G_GNUC_INTERNAL guint _lrg_ground_component_get_first_body (LrgGroundComponent *self);

G_END_DECLS
