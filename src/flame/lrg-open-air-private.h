/* lrg-open-air-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirNet asks an LrgOpenAir.  Not installed.
 */

#pragma once

#include "lrg-open-air.h"

G_BEGIN_DECLS

/* Whether anything in @world has asked for it yet: looking does not make one. */
G_GNUC_INTERNAL gboolean _lrg_open_air_is_used   (LrgWorld3D *world);
/* It was loaded from a level whose clock is @seconds behind that of this one. */
G_GNUC_INTERNAL void     _lrg_open_air_move_time (LrgOpenAir *self,
                                                  gdouble     seconds);

G_END_DECLS
