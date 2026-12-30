/* lrg-gauge.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../paint/lrg-paint-list.h"
#include "lrg-car-state.h"

G_BEGIN_DECLS

/**
 * LRG_GAUGE_ERROR:
 *
 * Errors of gauges.
 *
 * Since: 0.48
 */
#define LRG_GAUGE_ERROR (lrg_gauge_error_quark ())

/**
 * LrgGaugeError:
 * @LRG_GAUGE_ERROR_SPEC: a gauge cannot be like that
 * @LRG_GAUGE_ERROR_FILE: a *.gauges.yaml that cannot be read
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GAUGE_ERROR_SPEC,
	LRG_GAUGE_ERROR_FILE
} LrgGaugeError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_gauge_error_quark (void);

/**
 * LrgGaugeShows:
 * @LRG_GAUGE_SHOWS_VALUE: what lrg_gauge_set_value() says
 * @LRG_GAUGE_SHOWS_SPEED: m/s as the speedometer has it
 * @LRG_GAUGE_SHOWS_RPM: turns of the engine a minute
 * @LRG_GAUGE_SHOWS_FUEL: 0 to 1 of the tank, or of the battery of an electric car
 * @LRG_GAUGE_SHOWS_COOLANT: °C
 * @LRG_GAUGE_SHOWS_OIL_PRESSURE: kPa
 * @LRG_GAUGE_SHOWS_OIL_TEMPERATURE: °C
 * @LRG_GAUGE_SHOWS_VOLTS: V
 * @LRG_GAUGE_SHOWS_AMPS: A into the battery
 * @LRG_GAUGE_SHOWS_BOOST: kPa of the turbo above the air
 * @LRG_GAUGE_SHOWS_TIRE_PRESSURE: kPa of the tire with the least
 * @LRG_GAUGE_SHOWS_BRAKE_PRESSURE: kPa in the first circuit
 * @LRG_GAUGE_SHOWS_BRAKE_AIR: kPa in the tanks of air brakes
 * @LRG_GAUGE_SHOWS_BRAKE_HEAT: °C of the hottest disc
 * @LRG_GAUGE_SHOWS_GEAR: -1 for R, 0 for N, 1 and up
 * @LRG_GAUGE_SHOWS_PITCH: degrees that the nose is up
 * @LRG_GAUGE_SHOWS_ROLL: degrees that it leans to the right
 * @LRG_GAUGE_SHOWS_POWER: kW that the battery of an electric car gives
 * @LRG_GAUGE_SHOWS_HYDRAULICS: kPa behind the pump of a machine
 * @LRG_GAUGE_SHOWS_CABIN_TEMPERATURE: °C
 * @LRG_GAUGE_SHOWS_OUTSIDE_TEMPERATURE: °C
 * @LRG_GAUGE_SHOWS_ODOMETER: m that it has gone
 * @LRG_GAUGE_SHOWS_WARNINGS: the bits of #LrgCarWarning
 * @LRG_GAUGE_SHOWS_LAMPS: bit 0 indicators left, 1 right, 2 high beam, 3 low beam
 *
 * What a gauge is about.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GAUGE_SHOWS_VALUE,
	LRG_GAUGE_SHOWS_SPEED,
	LRG_GAUGE_SHOWS_RPM,
	LRG_GAUGE_SHOWS_FUEL,
	LRG_GAUGE_SHOWS_COOLANT,
	LRG_GAUGE_SHOWS_OIL_PRESSURE,
	LRG_GAUGE_SHOWS_OIL_TEMPERATURE,
	LRG_GAUGE_SHOWS_VOLTS,
	LRG_GAUGE_SHOWS_AMPS,
	LRG_GAUGE_SHOWS_BOOST,
	LRG_GAUGE_SHOWS_TIRE_PRESSURE,
	LRG_GAUGE_SHOWS_BRAKE_PRESSURE,
	LRG_GAUGE_SHOWS_BRAKE_AIR,
	LRG_GAUGE_SHOWS_BRAKE_HEAT,
	LRG_GAUGE_SHOWS_GEAR,
	LRG_GAUGE_SHOWS_PITCH,
	LRG_GAUGE_SHOWS_ROLL,
	LRG_GAUGE_SHOWS_POWER,
	LRG_GAUGE_SHOWS_HYDRAULICS,
	LRG_GAUGE_SHOWS_CABIN_TEMPERATURE,
	LRG_GAUGE_SHOWS_OUTSIDE_TEMPERATURE,
	LRG_GAUGE_SHOWS_ODOMETER,
	LRG_GAUGE_SHOWS_WARNINGS,
	LRG_GAUGE_SHOWS_LAMPS
} LrgGaugeShows;

/**
 * LrgGaugeStyle:
 * @LRG_GAUGE_STYLE_CLASSIC: black, white numbers, an orange needle, a metal rim
 * @LRG_GAUGE_STYLE_MODERN: dark, a thin ring that fills with light, a slim needle
 * @LRG_GAUGE_STYLE_DIGITAL: a screen: arcs of blocks and numbers of seven strokes
 * @LRG_GAUGE_STYLE_RALLY: large yellow numbers on black, a wide red needle
 * @LRG_GAUGE_STYLE_TRUCK: a white face with black numbers in a chrome rim
 *
 * How it looks.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GAUGE_STYLE_CLASSIC,
	LRG_GAUGE_STYLE_MODERN,
	LRG_GAUGE_STYLE_DIGITAL,
	LRG_GAUGE_STYLE_RALLY,
	LRG_GAUGE_STYLE_TRUCK
} LrgGaugeStyle;

/**
 * LrgGaugeShape:
 * @LRG_GAUGE_SHAPE_ROUND: a dial with a needle
 * @LRG_GAUGE_SHAPE_BAR: a bar that fills from the left
 * @LRG_GAUGE_SHAPE_NUMBER: a number
 * @LRG_GAUGE_SHAPE_ICONS: a row of lamps, for warnings and lamps
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_GAUGE_SHAPE_ROUND,
	LRG_GAUGE_SHAPE_BAR,
	LRG_GAUGE_SHAPE_NUMBER,
	LRG_GAUGE_SHAPE_ICONS
} LrgGaugeShape;

#define LRG_TYPE_GAUGE_SHOWS (lrg_gauge_shows_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_gauge_shows_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_GAUGE_STYLE (lrg_gauge_style_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_gauge_style_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_GAUGE_SHAPE (lrg_gauge_shape_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_gauge_shape_get_type (void) G_GNUC_CONST;

typedef struct _LrgGaugeSpec LrgGaugeSpec;

/**
 * LrgGaugeSpec:
 * @shows: what it is about
 * @style: how it looks
 * @shape: a dial, a bar, a number or lamps
 * @scale: what is shown is this times the reading: 3.6 makes km/h of m/s
 * @offset: and this more: 32 with a scale of 1.8 makes °F of °C
 * @least: where the scale begins, as shown
 * @most: where it ends
 * @red_below: red from here down, as shown; less than @least for none
 * @red_above: red from here up; more than @most for none
 * @major: from one number to the next
 * @minor: into how many parts small strokes divide that
 * @start: degrees clockwise from the top where the scale begins
 * @sweep: degrees that it goes on for; less than 0 for the other way round
 * @digits: digits after the point
 * @lag: s that the needle takes to be there, nearly
 * @unit: under the number, or "" for none
 * @ends: (array fixed-size=2): words in place of the first and last number, as E and F;
 *   "" for the numbers
 *
 * Since: 0.48
 */
struct _LrgGaugeSpec
{
	LrgGaugeShows shows;
	LrgGaugeStyle style;
	LrgGaugeShape shape;
	gdouble       scale;
	gdouble       offset;
	gdouble       least;
	gdouble       most;
	gdouble       red_below;
	gdouble       red_above;
	gdouble       major;
	guint         minor;
	gdouble       start;
	gdouble       sweep;
	guint         digits;
	gdouble       lag;
	gchar         unit[16];
	gchar         ends[2][8];
};

/**
 * lrg_gauge_spec_init:
 * @spec: (out caller-allocates): what to fill
 * @shows: what it is about
 * @style: how it looks
 *
 * What is usual for that: a speedometer to 220 km/h, revs to 7000 with a red end.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_spec_init (LrgGaugeSpec  *spec,
                          LrgGaugeShows  shows,
                          LrgGaugeStyle  style);

/**
 * lrg_gauge_spec_check:
 * @spec: an #LrgGaugeSpec
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE when there can be such a gauge, else %LRG_GAUGE_ERROR_SPEC
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gauge_spec_check (const LrgGaugeSpec  *spec,
                               GError             **error);

/**
 * lrg_gauge_find_value:
 * @shows: what a gauge is about
 * @reading: a car
 *
 * Returns: that of @reading which it is about, in the unit of #LrgGaugeShows
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_gauge_find_value (LrgGaugeShows        shows,
                              const LrgCarReading *reading);

#define LRG_TYPE_GAUGE (lrg_gauge_get_type ())

/**
 * LrgGauge:
 *
 * One gauge: a needle that follows a number, and its picture. It knows nothing of a window:
 * lrg_gauge_paint() writes into an #LrgPaintList, for a screen or for a dial in a level.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGauge, lrg_gauge, LRG, GAUGE, GObject)

/**
 * lrg_gauge_new:
 * @spec: what it is
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): it, or %NULL with %LRG_GAUGE_ERROR_SPEC
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGauge * lrg_gauge_new (const LrgGaugeSpec  *spec,
                          GError             **error);

/**
 * lrg_gauge_get_spec:
 * @self: an #LrgGauge
 * @out: (out caller-allocates): where to put it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_get_spec (LrgGauge     *self,
                         LrgGaugeSpec *out);

/**
 * lrg_gauge_set_value:
 * @self: an #LrgGauge
 * @value: in the unit of #LrgGaugeShows; the scale of the gauge is applied to it
 *
 * What it is to show. The needle goes there in lrg_gauge_step().
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_value (LrgGauge *self,
                          gdouble   value);

/**
 * lrg_gauge_get_shown:
 * @self: an #LrgGauge
 *
 * Returns: what one reads from it now, as shown: a needle that is on its way is not there
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_gauge_get_shown (LrgGauge *self);

/**
 * lrg_gauge_get_angle:
 * @self: an #LrgGauge
 *
 * Returns: degrees clockwise from the top that its needle points to
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_gauge_get_angle (LrgGauge *self);

/**
 * lrg_gauge_set_light:
 * @self: an #LrgGauge
 * @light: 0 to 1
 *
 * How brightly its own lamps shine. At 0 a dial is only seen by the light around it, and a
 * screen is dark.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_set_light (LrgGauge *self,
                          gdouble   light);

/**
 * lrg_gauge_step:
 * @self: an #LrgGauge
 * @seconds: of the time that is seen
 *
 * Moves the needle.
 *
 * Returns: %TRUE when its picture is another one now
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gauge_step (LrgGauge *self,
                         gdouble   seconds);

/**
 * lrg_gauge_jump:
 * @self: an #LrgGauge
 *
 * Puts the needle where it is going, without a way.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_jump (LrgGauge *self);

/**
 * lrg_gauge_paint:
 * @self: an #LrgGauge
 * @list: where to
 * @x: left edge
 * @y: upper edge
 * @width: of its box
 * @height: of its box; a dial is as large as fits and in the middle
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_gauge_paint (LrgGauge     *self,
                      LrgPaintList *list,
                      gfloat        x,
                      gfloat        y,
                      gfloat        width,
                      gfloat        height);

G_END_DECLS
