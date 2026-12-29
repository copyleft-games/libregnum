/* lrg-electrode.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Current that leaves a bare piece of metal into water or soil: what stands in its way,
 * and how many volts there are between two places on its way.
 *
 * docs/modules/electric/water-and-shock.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * lrg_electrode_get_volts:
 * @amps: that leave the electrode
 * @conductivity: of the liquid or soil, S/m
 * @depth: of it, in metres; 0 or less for one without an end
 * @near: metres from the electrode
 * @far: metres from it, further away
 *
 * Volts between two places. As far as the depth current spreads to all sides like
 * out of half a ball, and from there on like out of a pillar.
 *
 * Returns: volts; 0 when nothing conducts there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_electrode_get_volts (gdouble amps,
                                 gdouble conductivity,
                                 gdouble depth,
                                 gdouble near,
                                 gdouble far);

/**
 * lrg_electrode_get_ohms:
 * @conductivity: of the liquid or soil, S/m
 * @radius: of the electrode as half a ball, in metres
 * @depth: of the liquid, in metres; 0 or less for one without an end
 * @reach: as far as it goes, in metres
 *
 * Returns: ohms between an electrode and what is @reach away; %G_MAXDOUBLE when
 *   nothing conducts there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_electrode_get_ohms (gdouble conductivity,
                                gdouble radius,
                                gdouble depth,
                                gdouble reach);

/**
 * lrg_electrode_get_ground_ohms:
 * @ohm_metres: of the soil
 * @area: of a pool that stands on it, in m2
 *
 * Returns: ohms from a flat thing that lies on the ground into it
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_electrode_get_ground_ohms (gdouble ohm_metres,
                                       gdouble area);

G_END_DECLS
