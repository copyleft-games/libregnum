/* lrg-air-draught-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The rush of air through an opening, as a source of an LrgAirSound whose
 * samples are pascal at 1 m.  Private.
 */

#pragma once

#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_DRAUGHT (_lrg_air_draught_get_type ())

G_GNUC_INTERNAL G_DECLARE_FINAL_TYPE (LrgAirDraught, _lrg_air_draught, LRG, AIR_DRAUGHT, GObject)

G_GNUC_INTERNAL LrgAirDraught * _lrg_air_draught_new (guint64        seed);

/* m/s through m2, from the thread of the game; 0 fades it out. */
G_GNUC_INTERNAL void            _lrg_air_draught_set (LrgAirDraught *self,
                                                      gdouble        speed,
                                                      gdouble        area);

/* The sound power level of that in dB. */
G_GNUC_INTERNAL gdouble         _lrg_air_draught_get_power (gdouble speed,
                                                            gdouble area);

G_END_DECLS
