/* lrg-ocean-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For the other components of the ocean.  Private.
 */

#pragma once

#include "lrg-ocean-component.h"
#include "lrg-ocean-effects-private.h"

G_BEGIN_DECLS

/* Keeps the sea out of where @func says, for @owner (NULL: no more).  @owner has
 * to take it back before @user_data goes. */
G_GNUC_INTERNAL void _lrg_ocean_component_set_dry (LrgOceanComponent *self,
                                                   gpointer           owner,
                                                   LrgOceanDryFunc    func,
                                                   gpointer           user_data);

/* Drops, or bubbles, that the ocean of @world carries on and draws. */
G_GNUC_INTERNAL void _lrg_ocean_component_spray   (LrgWorld3D        *world,
                                                   gboolean           bubbles,
                                                   const gfloat      *point,
                                                   gfloat             radius,
                                                   const gfloat      *velocity,
                                                   gfloat             spread,
                                                   guint              n);

G_END_DECLS
