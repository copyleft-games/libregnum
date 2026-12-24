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

/* The wind of a level, for whoever asks for the velocity of the air. */
typedef struct
{
	GWeakRef     air;
	guint        wait;
	LrgAirState *state;        /* of this step, or NULL */
} LiquidWind;

G_GNUC_INTERNAL void _lrg_liquid_wind_init  (LiquidWind   *self);
G_GNUC_INTERNAL void _lrg_liquid_wind_clear (LiquidWind   *self);
/* Takes the state of now.  FALSE when the level has no moving air; @out_speed
 * is that of the weather. */
G_GNUC_INTERNAL gboolean _lrg_liquid_wind_take (LiquidWind   *self,
                                                LrgWorld3D   *world,
                                                gfloat       *out_speed);
/* An LrgAirVelocityFunc for a LiquidWind. */
G_GNUC_INTERNAL void _lrg_liquid_wind_at    (const gfloat *point,
                                             gfloat       *out_velocity,
                                             gpointer      user_data);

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
