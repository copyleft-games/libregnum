/* lrg-groom-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For the renderers inside the library that take meshes, not render items.
 * Not installed.
 */

#pragma once

#include "lrg-groom-component.h"

G_BEGIN_DECLS

/* One layer of the coat in the entity's space as it is now, bent by the
 * wind and the entity's motion, and the material it is drawn with (a new
 * reference, or NULL).  Works without a window.  NULL without a coat or for
 * a layer it does not have. */
G_GNUC_INTERNAL LrgMeshData * _lrg_groom_component_build_layer (LrgGroomComponent  *self,
                                                                guint               layer,
                                                                LrgGroomDetail      detail,
                                                                LrgMaterial       **out_material);

G_END_DECLS
