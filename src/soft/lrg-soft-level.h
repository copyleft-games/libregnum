/* lrg-soft-level.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The one LrgSoftWorld that everything soft in a level shares.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-soft-world.h"

G_BEGIN_DECLS

/**
 * lrg_soft_world_get_for_level:
 * @level: a level
 *
 * What `rod3d` and `softbody3d` of a level are in, so that they touch each other and its
 * bodies; it is made when somebody asks for the first time.  Hair, clothes and whatever
 * else is made in code belong into the same one.  It steps itself with the physics of the
 * level, its laws are what #LrgSubstanceParts says of `soft`, friction goes by the
 * materials of both.
 *
 * Returns: (transfer none): it; it lives as long as the level
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftWorld * lrg_soft_world_get_for_level (LrgWorld3D *level);

G_END_DECLS
