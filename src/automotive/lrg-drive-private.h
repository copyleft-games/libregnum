/* lrg-drive-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wheels and tracks in a level share.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

/* What the thing that a ray has hit is to drive on: its drive-surface3d, and its ground3d
 * when @sinks. */
G_GNUC_INTERNAL void _lrg_drive_feel_surface (LrgWorld3D      *home,
                                              const LrgRayHit *hit,
                                              gboolean         sinks,
                                              LrgMotorGround  *ground);

G_END_DECLS
