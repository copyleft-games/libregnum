/* lrg-look-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Parts that point at others: rods, arms, shafts.
 */

#pragma once

#include "lrg-entity3d.h"

G_BEGIN_DECLS

/* Turns @entity so that its x points to @to, a point of the world, and its z stays as near
 * as can be to where it was: that is the pin on which it turns. */
G_GNUC_INTERNAL void _lrg_entity3d_look (LrgEntity3D  *entity,
                                         const gfloat *to);

G_END_DECLS
