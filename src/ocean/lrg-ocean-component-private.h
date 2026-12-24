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

G_BEGIN_DECLS

/* Keeps the sea out of where @func says, for @owner (NULL: no more).  @owner has
 * to take it back before @user_data goes. */
G_GNUC_INTERNAL void _lrg_ocean_component_set_dry (LrgOceanComponent *self,
                                                   gpointer           owner,
                                                   LrgOceanDryFunc    func,
                                                   gpointer           user_data);

G_END_DECLS
