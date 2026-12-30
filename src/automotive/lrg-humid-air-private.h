/* lrg-humid-air-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How much water air can hold, for the cabin and its panes: the law that
 * lrg_surface_drops_get_vapour_difference() has, but with the same bits on every machine
 * and quick enough for thousands of cells.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

#define HUMID_ZERO        273.15
#define HUMID_AIR_HEAT    1006.0      /* J/(kg K) of air */
#define HUMID_LATENT      2.501e6     /* J/kg to make vapour of water of 0 °C */
#define HUMID_MELT        3.337e5     /* J/kg to melt ice */
#define HUMID_WATER_HEAT  4200.0      /* J/(kg K) */
#define HUMID_STEAM       461.5       /* J/(kg K), its gas constant */
#define HUMID_AIR         287.05      /* the same of dry air */
/* How warmth and vapour go through air beside each other (Lewis, at 0 to 40 °C): 0.87 */
#define HUMID_LEWIS_23    0.911       /* to the power of 2/3 */

/* kg of vapour in a m3 over water, and over ice, at @temperature in K */
G_GNUC_INTERNAL gdouble _lrg_humid_over_water (gdouble temperature);
G_GNUC_INTERNAL gdouble _lrg_humid_over_ice   (gdouble temperature);
/* kg/m3 of air */
G_GNUC_INTERNAL gdouble _lrg_humid_density    (gdouble temperature,
                                               gdouble pressure);
/* m/s with which vapour goes to a surface that gets @film W/(m2 K) */
G_GNUC_INTERNAL gdouble _lrg_humid_transfer   (gdouble film,
                                               gdouble density);

G_END_DECLS
