/* lrg-occupant-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the rest of the car needs of an LrgOccupant and nobody else.
 */

#pragma once

#include "lrg-occupant.h"

G_BEGIN_DECLS

/* 0 to 1: how far a bag of @volume m3 stands out with so much gas (J) in it. */
G_GNUC_INTERNAL gdouble _lrg_occupant_find_fill (gdouble  gas,
                                                 gdouble  volume,
                                                 gboolean unfolds);

/* Where they are when nothing happens. */
G_GNUC_INTERNAL void _lrg_occupant_read_rest (LrgOccupant        *self,
                                              LrgOccupantReading *out);

G_END_DECLS
