/* lrg-ground-spray-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a blast throws.  Not installed.
 */

#pragma once

#include "lrg-ground-spray.h"

G_BEGIN_DECLS

/* One clod as many lumps that fly about as it does; @of: how many clods there are. */
G_GNUC_INTERNAL void _lrg_ground_spray_burst (LrgGroundSpray *self,
                                              const gdouble  *place,
                                              const gdouble  *velocity,
                                              gfloat          radius,
                                              guint           soil,
                                              guint           of,
                                              gfloat          much);
/* The dust over a crater of @radius. */
G_GNUC_INTERNAL void _lrg_ground_spray_cloud (LrgGroundSpray *self,
                                              const gdouble  *place,
                                              const gdouble  *masses,
                                              gdouble         radius,
                                              gfloat          much);

G_END_DECLS
