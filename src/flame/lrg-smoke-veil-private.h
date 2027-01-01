/* lrg-smoke-veil-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgAirNet asks an LrgSmokeVeil.  Not installed.
 */

#pragma once

#include "lrg-smoke-veil.h"

G_BEGIN_DECLS

/* Whether anything in @world has asked for it yet: looking does not make one. */
G_GNUC_INTERNAL gboolean _lrg_smoke_veil_is_used   (LrgWorld3D *world);
/* It was loaded from a level whose clock is @seconds behind that of this one. */
G_GNUC_INTERNAL void     _lrg_smoke_veil_move_time (LrgSmokeVeil *self,
                                                    gdouble     seconds);

/* Puff @index of those there are now: its middle, one sigma and the optical depth through it */
G_GNUC_INTERNAL gboolean _lrg_smoke_veil_peek      (LrgSmokeVeil *self,
                                                    guint         index,
                                                    gdouble      *out_at,
                                                    gdouble      *out_radius,
                                                    gdouble      *out_depth);

G_END_DECLS
