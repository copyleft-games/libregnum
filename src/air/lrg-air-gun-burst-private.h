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
/* Water that a bullet of @energy J throws up where it goes in. */
G_GNUC_INTERNAL AirGunBurst * _lrg_air_gun_splash_new (LrgWorld3D   *world,
                                                       const gfloat *at,
                                                       gdouble       energy,
                                                       guint32       luck,
                                                       gdouble       time);
/* The hollow that one tears on its way from @from to @to, @wide m in radius, and the bubbles that it
 * falls to and that rise to @surface. */
G_GNUC_INTERNAL AirGunBurst * _lrg_air_gun_wake_new   (LrgWorld3D   *world,
                                                       const gfloat *from,
                                                       const gfloat *to,
                                                       gfloat        wide,
                                                       gfloat        surface,
                                                       guint32       luck,
                                                       gdouble       time);
/* The next piece of the same way.  FALSE when @self does not end at @from. */
G_GNUC_INTERNAL gboolean      _lrg_air_gun_wake_add   (AirGunBurst  *self,
                                                       const gfloat *from,
                                                       const gfloat *to,
                                                       gfloat        wide,
                                                       guint32       luck,
                                                       gdouble       time);
/* FALSE: it is over */
G_GNUC_INTERNAL gboolean      _lrg_air_gun_burst_step (AirGunBurst  *self,
                                                       gdouble       time);
G_GNUC_INTERNAL void          _lrg_air_gun_burst_free (AirGunBurst  *self);

G_END_DECLS
