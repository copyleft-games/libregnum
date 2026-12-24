/* lrg-liquid-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the liquid components of one world share.  Not installed.
 */

#pragma once

#include "lrg-buoyancy.h"

G_BEGIN_DECLS

/* One LrgBuoyancy for a physics world, however many components want bodies to
 * float in it: two would lift them twice. */
typedef struct
{
	guint             users;
	LrgDynamicsWorld *physics;     /* kept by @buoyancy */
	LrgBuoyancy      *buoyancy;
	GHashTable       *basins;      /* LrgWaterComponent -> LrgLiquidBasin */
} LrgLiquidFloating;

G_GNUC_INTERNAL LrgLiquidFloating * _lrg_liquid_floating_join  (LrgDynamicsWorld  *physics);
G_GNUC_INTERNAL void                _lrg_liquid_floating_leave (LrgLiquidFloating *self);

G_END_DECLS
