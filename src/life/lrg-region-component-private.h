/* lrg-region-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ecology.h"
#include "lrg-region-component.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL
LrgEcology * _lrg_region_component_get_land (LrgRegionComponent *self);
/* Is a region of @land from now on, called @name; with an error said, it is not tried
 * again. */
G_GNUC_INTERNAL
void _lrg_region_component_enter (LrgRegionComponent *self,
                                  LrgEcology         *land,
                                  const gchar        *name);
G_GNUC_INTERNAL
void _lrg_region_component_leave (LrgRegionComponent *self);

G_END_DECLS
