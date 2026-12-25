/* lrg-air-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-component.h"

G_BEGIN_DECLS

/* The air of every room as numbers: a point in it, Pa, K, and kg/m3 of each
 * species.  Rooms get other ids on another run, but the same place. */
#define AIR_ROOM_FLOATS (5u + LRG_AIR_N_SPECIES)

G_GNUC_INTERNAL GArray * _lrg_air_flow_read_rooms  (LrgAirFlow   *flow);     /* gfloat; empty for NULL */
G_GNUC_INTERNAL void     _lrg_air_flow_write_rooms (LrgAirFlow   *flow,
                                                    const gfloat *numbers,
                                                    guint         n_rooms);

/* The box and the cells of the grid that it gives its level, before there is
 * one.  FALSE when it is off, or has neither sound nor wind. */
G_GNUC_INTERNAL gboolean _lrg_air_component_get_box (LrgAirComponent *self,
                                                     gfloat          *min,
                                                     gfloat          *size,
                                                     gfloat          *cell);

G_END_DECLS
