/* lrg-air-save-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of the air tell a saved game or another machine about
 * themselves, and take back.  Nothing here trusts what it reads.
 */

#pragma once

#include "lrg-air-charge-component.h"
#include "lrg-air-gun-component.h"
#include "lrg-air-pane-component.h"
#include "lrg-air-smoke.h"
#include "lrg-air-wind.h"

G_BEGIN_DECLS

/* Where the gusts are: drift along x, y, z in metres.  With the seed, speed and
 * heading that is all of them. */
G_GNUC_INTERNAL void     _lrg_air_wind_get_drift (LrgAirWind    *self,
                                                  gdouble       *out);
G_GNUC_INTERNAL void     _lrg_air_wind_set_drift (LrgAirWind    *self,
                                                  const gdouble *drift);

/* Moves such a drift on by some seconds of wind; @angle in radians. */
G_GNUC_INTERNAL void     _lrg_air_wind_drift     (gdouble       *drift,
                                                  gdouble        angle,
                                                  gdouble        speed,
                                                  gdouble        seconds);

/* The box with its air and smoke, packed; NULL when nothing is in it that can be
 * seen or felt.  FALSE for text that is no such thing (nothing changes then). */
G_GNUC_INTERNAL gchar *  _lrg_air_smoke_to_text   (LrgAirSmoke  *self);
G_GNUC_INTERNAL gboolean _lrg_air_smoke_from_text (LrgAirSmoke  *self,
                                                   const gchar  *text);

/* The air around in all of the box and no smoke: that of a saved game without. */
G_GNUC_INTERNAL void     _lrg_air_smoke_clear     (LrgAirSmoke  *self);

/* The pieces of a broken pane. */
#define AIR_SHARD_FLOATS 22      /* turn 9, place 3, m/s 3, 1/s 3, size 3, kg */
G_GNUC_INTERNAL GArray * _lrg_air_pane_component_get_shards (LrgAirPaneComponent *self);
G_GNUC_INTERNAL void     _lrg_air_pane_component_set_shards (LrgAirPaneComponent *self,
                                                             const gfloat        *numbers,
                                                             guint                n_shards);

/* A charge: gone off or not, and the seconds it still has (< 0: it waits). */
G_GNUC_INTERNAL void     _lrg_air_charge_component_get_state (LrgAirChargeComponent *self,
                                                              gboolean              *out_gone,
                                                              gdouble               *out_left);
G_GNUC_INTERNAL void     _lrg_air_charge_component_set_state (LrgAirChargeComponent *self,
                                                              gboolean               gone,
                                                              gdouble                left);

/* A gun: rounds that are left, shots that were fired and where its luck is. */
typedef struct
{
	guint   rounds;
	guint   count;
	guint   first;
	guint64 luck;
} AirGunState;

G_GNUC_INTERNAL void     _lrg_air_gun_component_get_state (LrgAirGunComponent *self,
                                                           AirGunState        *out);
G_GNUC_INTERNAL void     _lrg_air_gun_component_set_state (LrgAirGunComponent *self,
                                                           const AirGunState  *state);

G_END_DECLS
