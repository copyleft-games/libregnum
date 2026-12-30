/* lrg-air-hole-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Air that goes out of a hole: of a tire, or of the tank and the lines of air brakes.
 */

#pragma once

#include <glib.h>
#include <math.h>

#include "../core/lrg-detmath-private.h"

G_BEGIN_DECLS

#define LRG_AIR_GAS   287.05    /* J/(kg K): the gas constant of dry air, ISO 2533 */
#define LRG_AIR_GAMMA 1.4       /* the ratio of its specific heats, ISO 2533 */

/* How much of a hole the air uses: 0.8 for a short one with rough edges (Perry and Green,
 * Chemical Engineers' Handbook, orifices in compressible flow: 0.75 to 0.85). */
#define LRG_AIR_HOLE  0.8

/* kg/s from @inside to @outside (Pa, absolute) at @kelvin through @area m2; less than
 * nothing when it goes in.  The law of a nozzle without losses: below 0.528 of the pressure
 * the air has the speed of sound in the hole, and what is outside no longer counts. */
static inline gdouble
lrg_air_hole_get_flow (gdouble inside,
                       gdouble outside,
                       gdouble kelvin,
                       gdouble area)
{
	const gdouble high = MAX (inside, outside);
	const gdouble low = MAX (MIN (inside, outside), 0.0);
	gdouble       ratio, flow;

	if (!(high > 0.0) || !(area > 0.0) || !(kelvin > 1.0))
		return 0.0;
	ratio = low / high;
	if (ratio <= 0.528282)
		flow = 0.684731;
	else
	{
		const gdouble a = lrg_det_pow (ratio, 2.0 / LRG_AIR_GAMMA);

		flow = sqrt (MAX (2.0 * LRG_AIR_GAMMA / (LRG_AIR_GAMMA - 1.0) * (a - lrg_det_pow (ratio, (LRG_AIR_GAMMA + 1.0) / LRG_AIR_GAMMA)), 0.0));
	}
	flow *= LRG_AIR_HOLE * area * high / sqrt (LRG_AIR_GAS * kelvin);
	return inside >= outside ? flow : -flow;
}

G_END_DECLS
