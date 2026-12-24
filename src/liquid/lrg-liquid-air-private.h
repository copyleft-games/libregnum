/* lrg-liquid-air-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What liquid in a level has to do with the air: the wind on it, what of it is
 * heard, and that deep liquid is a floor to the air.  Private.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-buoyancy.h"
#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

typedef struct _LiquidAir LiquidAir;

G_GNUC_INTERNAL LiquidAir * _lrg_liquid_air_new   (void);
G_GNUC_INTERNAL void        _lrg_liquid_air_free  (LiquidAir     *self);

/* Before each lrg_liquid_flow_advance().  @buoyancy may be NULL; @own is the
 * grid the flow works on. */
G_GNUC_INTERNAL void        _lrg_liquid_air_step  (LiquidAir     *self,
                                                   LrgWorld3D    *world,
                                                   LrgLiquidFlow *flow,
                                                   LrgBuoyancy   *buoyancy,
                                                   LrgAirGrid    *own,
                                                   gfloat         dt);

/* The flow goes, or the component leaves the level (@world may be NULL). */
G_GNUC_INTERNAL void        _lrg_liquid_air_leave (LiquidAir     *self,
                                                   LrgWorld3D    *world);

G_END_DECLS
