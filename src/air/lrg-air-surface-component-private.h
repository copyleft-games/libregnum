/* lrg-air-surface-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How the grid sees that a surface changed.  Private.
 */

#pragma once

#include "lrg-air-surface-component.h"

G_BEGIN_DECLS

/* Another number after each change of the material. */
G_GNUC_INTERNAL guint _lrg_air_surface_component_get_version (LrgAirSurfaceComponent *self);

/* A surface nobody put there: a panel that knows what it is made of made it, for its holes.
 * It is not what somebody said by hand. */
G_GNUC_INTERNAL void     _lrg_air_surface_component_set_made (LrgAirSurfaceComponent *self);
G_GNUC_INTERNAL gboolean _lrg_air_surface_component_is_made  (LrgAirSurfaceComponent *self);

G_END_DECLS
