/* lrg-ground-dirt-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wheels and tracks throw onto what they carry: mud and dust for each condition3d of
 * a vehicle.  Nothing of the simulation depends on it.  Not installed.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-ground.h"

G_BEGIN_DECLS

typedef struct _LrgGroundDirt LrgGroundDirt;

G_GNUC_INTERNAL LrgGroundDirt * _lrg_ground_dirt_new    (void);
G_GNUC_INTERNAL void            _lrg_ground_dirt_free   (LrgGroundDirt *self);
/* After each step of the world. */
G_GNUC_INTERNAL void            _lrg_ground_dirt_follow (LrgGroundDirt *self,
                                                         LrgWorld3D    *world,
                                                         LrgGround     *ground,
                                                         gdouble        seconds);

G_END_DECLS
