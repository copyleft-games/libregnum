/* lrg-tow-line-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a winch does with its rope.  Not installed.
 */

#pragma once

#include "lrg-tow-line.h"

G_BEGIN_DECLS

/* For the steps to come: it is wound in with @speed m/s without a load, and with @slope m/s
 * less for each N that it pulls with; less than nothing: it is let out.  It never gets
 * shorter than @least m.  What pulls harder than @holds N draws rope off the drum; 0:
 * nothing does. */
G_GNUC_INTERNAL void    _lrg_tow_line_reel      (LrgTowLine *self,
                                                 gdouble     speed,
                                                 gdouble     slope,
                                                 gdouble     least,
                                                 gdouble     most,
                                                 gdouble     holds);
/* m/s that came in with the last step */
G_GNUC_INTERNAL gdouble _lrg_tow_line_get_reeled (LrgTowLine *self);

G_END_DECLS
