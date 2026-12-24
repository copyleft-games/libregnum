/* lrg-air-slice.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSlice: a flat cut through the air of a level, to look at: pressure,
 * wind, temperature, smoke or a gas as colours.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../debug/lrg-debug-draw.h"
#include "lrg-air-flow.h"

G_BEGIN_DECLS

/**
 * LrgAirQuantity:
 * @LRG_AIR_QUANTITY_PRESSURE: Pa over that outside at the same height
 * @LRG_AIR_QUANTITY_WIND: how fast the air is, m/s
 * @LRG_AIR_QUANTITY_TEMPERATURE: degrees Celsius
 * @LRG_AIR_QUANTITY_SMOKE: soot, mg/m3
 * @LRG_AIR_QUANTITY_GAS: the share of one gas in the air, in percent of its volume
 *
 * What a slice shows.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_AIR_QUANTITY_PRESSURE,
	LRG_AIR_QUANTITY_WIND,
	LRG_AIR_QUANTITY_TEMPERATURE,
	LRG_AIR_QUANTITY_SMOKE,
	LRG_AIR_QUANTITY_GAS
} LrgAirQuantity;

LRG_AVAILABLE_IN_ALL
GType lrg_air_quantity_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_QUANTITY (lrg_air_quantity_get_type ())

#define LRG_TYPE_AIR_SLICE (lrg_air_slice_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSlice, lrg_air_slice, LRG, AIR_SLICE, GObject)

/**
 * lrg_air_slice_new:
 * @state: the air
 * @quantity: what to show
 * @species: which gas, for %LRG_AIR_QUANTITY_GAS
 * @min: (array fixed-size=3): smallest corner of the box it goes through
 * @max: (array fixed-size=3): largest corner
 * @axis: 0, 1 or 2: the axis it stands across: 1 is a floor plan
 * @at: where on that axis
 * @cell: metres between points; more when there would be over 256 along a side
 *
 * Looks at the air in a plane.
 *
 * Returns: (transfer full): a new #LrgAirSlice
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirSlice * lrg_air_slice_new (LrgAirState    *state,
                                 LrgAirQuantity  quantity,
                                 LrgAirSpecies   species,
                                 const gfloat   *min,
                                 const gfloat   *max,
                                 guint           axis,
                                 gfloat          at,
                                 gfloat          cell);

/**
 * lrg_air_slice_get_size:
 * @self: an #LrgAirSlice
 * @out_width: (out): points along its first axis: x, or z when it stands across x
 * @out_height: (out): points along its second
 *
 * How many points it has.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_slice_get_size (LrgAirSlice *self,
                             guint       *out_width,
                             guint       *out_height);

/**
 * lrg_air_slice_get_value:
 * @self: an #LrgAirSlice
 * @x: a point along its first axis
 * @y: along its second
 * @out_value: (out): the number there
 *
 * One point.
 *
 * Returns: %FALSE in something solid and beyond its edge
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_slice_get_value (LrgAirSlice *self,
                                  guint        x,
                                  guint        y,
                                  gfloat      *out_value);

/**
 * lrg_air_slice_get_range:
 * @self: an #LrgAirSlice
 * @out_low: (out): what the first colour stands for
 * @out_high: (out): what the last one stands for
 *
 * What the colours mean: at first the numbers there are, and for pressure as
 * much below as above 0.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_slice_get_range (LrgAirSlice *self,
                              gfloat      *out_low,
                              gfloat      *out_high);

/**
 * lrg_air_slice_set_range:
 * @self: an #LrgAirSlice
 * @low: what the first colour stands for
 * @high: what the last one stands for, more than @low
 *
 * Fixes the colours, so that they mean the same from frame to frame.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_slice_set_range (LrgAirSlice *self,
                              gfloat       low,
                              gfloat       high);

/**
 * lrg_air_slice_get_unit:
 * @self: an #LrgAirSlice
 *
 * Returns: (transfer none): the unit of its numbers
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_air_slice_get_unit (LrgAirSlice *self);

/**
 * lrg_air_slice_get_color:
 * @self: an #LrgAirSlice
 * @value: a number
 * @out_color: (out caller-allocates) (array fixed-size=3): red, green and blue, 0 to 1
 *
 * The colour of a number, for a legend.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_slice_get_color (LrgAirSlice *self,
                              gfloat       value,
                              gfloat      *out_color);

/**
 * lrg_air_slice_debug_draw:
 * @self: an #LrgAirSlice
 * @draw: where it goes
 * @opacity: 0 to 1
 * @arrows: whether the wind is shown as arrows too
 *
 * Draws it where it is.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_slice_debug_draw (LrgAirSlice  *self,
                               LrgDebugDraw *draw,
                               gfloat        opacity,
                               gboolean      arrows);

G_END_DECLS
