/* lrg-vehicle-part-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the components share that show or play what a vehicle does: finding it, and what
 * the ground under a wheel is like.
 */

#pragma once

#include "lrg-motor-vehicle-component.h"

G_BEGIN_DECLS

/* Ground as one hears and sees it, each from 0 to 1. */
typedef struct
{
	gfloat roughness;           /* 0.3 is asphalt, 1 coarse stones */
	gfloat looseness;           /* 1 gives way: gravel, snow */
	gfloat wetness;
} VehicleGround;

/* Where a wheel stands on the ground, and how it is dragged over it. */
typedef struct
{
	gfloat        at[3];        /* m, in the middle of what touches */
	gfloat        normal[3];
	gfloat        ahead[3];     /* where the wheel points, along the ground */
	gfloat        aside[3];     /* to its right */
	gfloat        width;        /* m that one tire touches across, and along */
	gfloat        length;
	gfloat        twin;         /* m between the middles of twin tires, 0 for one tire */
	gfloat        load;         /* N on one tire */
	gfloat        nominal;      /* N that it is made for */
	gfloat        slide;        /* m/s */
	guint         body;         /* that it stands on */
	VehicleGround ground;
} VehicleFoot;

/* The vehicle on the entity of @component or on the nearest one above it that has one.
 * NULL without, while it is switched off, or without a file.  @out_entity is the entity
 * that carries it. */
G_GNUC_INTERNAL LrgMotorVehicle * _lrg_vehicle_part_find         (LrgComponent         *component,
                                                                  LrgEntity3D         **out_entity);

/* A drive-surface3d says only how the ground grips, so the rest is guessed from that. */
G_GNUC_INTERNAL void              _lrg_vehicle_part_judge_ground (const LrgMotorGround *ground,
                                                                  VehicleGround        *out);

/* FALSE when there is no such wheel or it is in the air. */
G_GNUC_INTERNAL gboolean          _lrg_vehicle_part_get_foot     (LrgMotorVehicle           *vehicle,
                                                                  const LrgMotorVehicleSpec *spec,
                                                                  guint                      axle,
                                                                  guint                      side,
                                                                  VehicleFoot               *out);

/* A seed that is the same each time a level is played: of the name of the vehicle's entity. */
G_GNUC_INTERNAL guint32           _lrg_vehicle_part_get_seed     (LrgEntity3D          *vehicle,
                                                                  guint                 own);

G_END_DECLS
