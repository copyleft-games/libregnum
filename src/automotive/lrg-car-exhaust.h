/* lrg-car-exhaust.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What comes out of the exhaust of an engine.
 *
 * docs/modules/automotive/exhaust.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"

G_BEGIN_DECLS

typedef struct _LrgCarExhaustInput LrgCarExhaustInput;
typedef struct _LrgCarExhaust      LrgCarExhaust;

/**
 * LrgCarExhaustInput:
 * @diesel: whether it burns diesel, else petrol
 * @treated: whether it has a catalyst, and a diesel a filter for soot
 * @fuel: kg/s that it burns
 * @heat: W that go into the exhaust
 * @load: 0 to 1 of what it can do at its speed
 * @coolant: °C; a catalyst works about when this is above 40
 * @worn: 0 to 1; a worn engine burns oil
 * @coolant_burnt: l/s of coolant that come along, through a broken gasket
 * @outside: °C
 * @humidity: of the air outside, 0 to 1
 *
 * What an engine does, for lrg_car_exhaust_find().
 *
 * Since: 0.48
 */
struct _LrgCarExhaustInput
{
	gboolean diesel;
	gboolean treated;
	gdouble  fuel;
	gdouble  heat;
	gdouble  load;
	gdouble  coolant;
	gdouble  worn;
	gdouble  coolant_burnt;
	gdouble  outside;
	gdouble  humidity;
};

/**
 * LrgCarExhaust:
 * @flow: kg/s of all of it together
 * @oxygen: kg/s that the engine takes out of the air
 * @carbon_dioxide: kg/s
 * @carbon_monoxide: kg/s
 * @water: kg/s
 * @soot: kg/s
 * @heat: W above the air outside, at the end of the pipe
 * @temperature: °C at the end of the pipe
 * @vapour: 0 to 1: how white it is of water that turns to drops
 * @dark: 0 to 1: how black it is of soot
 * @blue: 0 to 1: how blue it is of burnt oil
 *
 * What comes out of the end of the pipe.
 *
 * Since: 0.48
 */
struct _LrgCarExhaust
{
	gdouble flow;
	gdouble oxygen;
	gdouble carbon_dioxide;
	gdouble carbon_monoxide;
	gdouble water;
	gdouble soot;
	gdouble heat;
	gdouble temperature;
	gdouble vapour;
	gdouble dark;
	gdouble blue;
};

/**
 * lrg_car_exhaust_find:
 * @in: what the engine does
 * @out: (out caller-allocates): what comes out
 *
 * Works out what the burnt fuel becomes. Nothing is remembered from one call to the next.
 * An engine that burns nothing gives nothing.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_exhaust_find (const LrgCarExhaustInput *in,
                           LrgCarExhaust            *out);

G_END_DECLS
