/* lrg-flight-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ballistics-private.h"
#include "lrg-flight.h"

G_BEGIN_DECLS

/* kg m2 about its own axis, and across it: those of a cylinder */
G_GNUC_INTERNAL
void     _lrg_flight_inertia      (const LrgLoad *load,
                                   gdouble       *along,
                                   gdouble       *across);
/* what shows of something @yaw off its way, m2 */
G_GNUC_INTERNAL
gdouble  _lrg_flight_shown        (const LrgLoad *load,
                                   gdouble        yaw);
/* It was in somebody for @depth m and turned there from @yaw_in to @yaw_out. */
G_GNUC_INTERNAL
void     _lrg_flight_leave_tissue (LrgFlight           *self,
                                   gdouble              yaw_out,
                                   gdouble              depth,
                                   gdouble              density,
                                   const LrgBallistics *rules);
/* What is left has another shape: it goes on turning as fast as before. */
G_GNUC_INTERNAL
void     _lrg_flight_set_shape    (LrgFlight *self,
                                   gdouble    mass,
                                   gdouble    diameter,
                                   gdouble    length);

G_END_DECLS
