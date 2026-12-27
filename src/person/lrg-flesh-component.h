/* lrg-flesh-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFleshComponent: the soft parts of somebody in a level, beside their person3d.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "../soft/lrg-flesh.h"

G_BEGIN_DECLS

#define LRG_TYPE_FLESH_COMPONENT (lrg_flesh_component_get_type ())

/**
 * LrgFleshComponent:
 *
 * Where the part "flesh" of #LrgSubstanceParts is on, belly, seat, thighs, calves, arms and
 * cheeks of the person beside it come after the bones, are pressed by what touches them, and
 * soften falls.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFleshComponent, lrg_flesh_component, LRG, FLESH_COMPONENT, LrgComponent)

/**
 * lrg_flesh_component_new:
 *
 * Returns: (transfer full): a new #LrgFleshComponent
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgFleshComponent * lrg_flesh_component_new (void);

/**
 * lrg_flesh_component_get_flesh:
 * @self: an #LrgFleshComponent
 *
 * Returns: (transfer none) (nullable): it, while the part is on and there is a body
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgFlesh * lrg_flesh_component_get_flesh (LrgFleshComponent *self);

/**
 * lrg_flesh_component_hit:
 * @self: an #LrgFleshComponent
 * @at: (array fixed-size=3): where, in the world
 * @impulse: (array fixed-size=3): N s, in the world
 *
 * A blow by something that is no body in physics.  A #LrgWoundComponent beside it does this
 * for a bullet.  See lrg_flesh_hit() for who has to push the body.
 *
 * Returns: %FALSE when there is no flesh now
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_component_hit (LrgFleshComponent *self,
                                  const gfloat      *at,
                                  const gfloat      *impulse);

/**
 * lrg_flesh_component_save:
 * @self: an #LrgFleshComponent
 *
 * Returns: (transfer full): how the flesh is, as bytes; empty while there is none
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_flesh_component_save (LrgFleshComponent *self);

/**
 * lrg_flesh_component_load:
 * @self: an #LrgFleshComponent
 * @data: from lrg_flesh_component_save()
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE with @error set when these are not its bytes
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_flesh_component_load (LrgFleshComponent  *self,
                                   GBytes             *data,
                                   GError            **error);

G_END_DECLS
