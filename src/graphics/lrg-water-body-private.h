/* lrg-water-body-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal queries of LrgWaterBody.  Not installed.
 */

#pragma once

#include "lrg-water-body.h"

G_BEGIN_DECLS

/* The distance from a point of the body's space to its outline, negative
 * outside: what its shore foam is made from. */
G_GNUC_INTERNAL void _lrg_water_body_get_edge (LrgWaterBody *self,
                                               gfloat        x,
                                               gfloat        z,
                                               gfloat       *out_edge);

G_END_DECLS
