/* lrg-ground-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ground-component.h"
#include "lrg-ground-renderer.h"
#include "lrg-ground-shape.h"

G_BEGIN_DECLS

/* Whether @body goes through the bodies of the ground: what cuts into soil must not stand
 * on top of it. */
G_GNUC_INTERNAL void  _lrg_ground_component_let_through    (LrgGroundComponent *self,
                                                            guint               body,
                                                            gboolean            through);
/* The first of its bodies, %LRG_PHYSICS_NO_BODY for none.  Another one: they were made anew. */
G_GNUC_INTERNAL guint _lrg_ground_component_get_first_body (LrgGroundComponent *self);
/* For an editor: it is shaped by @shape, whatever file `shaped` names.  NULL: by that file */
G_GNUC_INTERNAL void  _lrg_ground_component_give_shape     (LrgGroundComponent *self,
                                                            LrgGroundShape     *shape);
/* A sole presses, on columns fine enough to show it.  Returns m that it went in. */
G_GNUC_INTERNAL gdouble _lrg_ground_component_tread (LrgGroundComponent *self,
                                                     gdouble             x,
                                                     gdouble             z,
                                                     gdouble             half_x,
                                                     gdouble             half_z,
                                                     gdouble             turn,
                                                     gdouble             tilt,
                                                     LrgGroundShapeFunc  func,
                                                     gpointer            user_data,
                                                     gdouble             force);
/* What draws it, NULL when it is not drawn */
G_GNUC_INTERNAL LrgGroundRenderer * _lrg_ground_component_need_renderer (LrgGroundComponent *self);

/* Whether it takes the place of a landscape, which then has no surface there */
G_GNUC_INTERNAL gboolean _lrg_ground_component_is_in_landscape (LrgGroundComponent *self);

G_END_DECLS
