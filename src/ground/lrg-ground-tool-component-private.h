/* lrg-ground-tool-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a tool shows of its load.  Not installed.
 */

#pragma once

#include "lrg-ground.h"
#include "lrg-ground-tool-component.h"

G_BEGIN_DECLS

/* What is in a bucket, by soil; NULL for a blade and for an empty one */
G_GNUC_INTERNAL const gdouble * _lrg_ground_tool_component_get_masses (LrgGroundToolComponent *self,
                                                                       LrgGround              *ground,
                                                                       gdouble                *load);
/* What fell out of it since it was asked last: kg by soil.  Only for the picture. */
G_GNUC_INTERNAL gboolean        _lrg_ground_tool_component_take_fallen (LrgGroundToolComponent *self,
                                                                        LrgGround              *ground,
                                                                        gdouble                *masses);

G_END_DECLS
