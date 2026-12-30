/* lrg-footing-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How wheels and tracks stand in soil, for those who draw it.  Not installed.
 */

#pragma once

#include "../ground/lrg-ground.h"
#include "lrg-motor-vehicle.h"
#include "lrg-track-drive.h"

G_BEGIN_DECLS

typedef struct
{
	LrgGround *ground;          /* not owned */
	gdouble    at[2];           /* m, x and z of the middle of what it presses on */
	gdouble    ahead[2];        /* where it points, of length 1 */
	gdouble    height;          /* m, of the ground right behind it */
	gdouble    length;          /* m */
	gdouble    width;
	gdouble    along;           /* m that it has rolled */
	gdouble    goes;            /* m/s over the ground */
	gdouble    slides;          /* m/s that its tread goes back over the ground */
	gdouble    lug;             /* m that the tread stands out */
	gdouble    sunk;            /* m */
	gdouble    radius;          /* m, of the wheel, 0 for a track */
	gdouble    thrown;          /* kg in the last step */
	guint      soil;
	gboolean   crawler;
} LrgFooting;

/* FALSE: it does not stand in soil. */
G_GNUC_INTERNAL gboolean _lrg_motor_vehicle_get_footing (LrgMotorVehicle *self,
                                                         guint            axle,
                                                         guint            side,
                                                         LrgFooting      *out);
G_GNUC_INTERNAL gboolean _lrg_track_drive_get_footing   (LrgTrackDrive   *self,
                                                         guint            side,
                                                         LrgFooting      *out);

G_END_DECLS
