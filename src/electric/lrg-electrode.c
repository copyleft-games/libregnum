/* lrg-electrode.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ohm's law in space: E = I / (conductivity x the area the current goes through).
 */

#include "config.h"

#include <math.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-electrode.h"

gdouble
lrg_electrode_get_volts (gdouble amps,
                         gdouble conductivity,
                         gdouble depth,
                         gdouble near,
                         gdouble far)
{
	const gdouble each = conductivity > 0.0 ? amps / (2.0 * LRG_DET_PI * conductivity) : 0.0;
	gdouble       volts = 0.0;
	gdouble       edge;

	if (!isfinite (each) || !(near > 0.0) || !(far > near))
		return 0.0;
	edge = depth > 0.0 ? CLAMP (depth, near, far) : far;
	/* half balls: 2 pi d2, then pillars: 2 pi d depth */
	volts = each * (1.0 / near - 1.0 / edge);
	if (far > edge)
		volts += each / depth * lrg_det_log (far / edge);
	return volts;
}

gdouble
lrg_electrode_get_ohms (gdouble conductivity,
                        gdouble radius,
                        gdouble depth,
                        gdouble reach)
{
	if (!(conductivity > 0.0) || !(radius > 0.0))
		return G_MAXDOUBLE;
	return lrg_electrode_get_volts (1.0, conductivity, depth, radius, MAX (reach, 2.0 * radius));
}

gdouble
lrg_electrode_get_ground_ohms (gdouble ohm_metres,
                               gdouble area)
{
	if (!(ohm_metres > 0.0) || !(area > 0.0))
		return G_MAXDOUBLE;
	return 0.25 * ohm_metres * sqrt (LRG_DET_PI / area);
}
