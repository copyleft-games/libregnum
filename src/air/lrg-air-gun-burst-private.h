/* lrg-air-gun-burst-private.h - a bullet that flashes or bursts where it hits
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct _AirGunBurst AirGunBurst;

/* At @at, off a face with @normal: @heat J that burn, @blast J that burst, @time s of the
 * level.  Lights what burns there, and the wave is that of an `air-charge3d`. */
G_GNUC_INTERNAL AirGunBurst * _lrg_air_gun_burst_new  (LrgWorld3D   *world,
                                                       const gfloat *at,
                                                       const gfloat *normal,
                                                       gdouble       heat,
                                                       gdouble       blast,
                                                       guint32       luck,
                                                       gdouble       time);
/* FALSE: it is over */
G_GNUC_INTERNAL gboolean      _lrg_air_gun_burst_step (AirGunBurst  *self,
                                                       gdouble       time);
G_GNUC_INTERNAL void          _lrg_air_gun_burst_free (AirGunBurst  *self);

G_END_DECLS
