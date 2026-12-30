/* lrg-humid-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "../core/lrg-detmath-private.h"
#include "lrg-humid-air-private.h"

/* the table: K of its first row, rows in a K, rows */
#define COLDEST 173.15
#define FINE    2.0
#define ROWS    601

static gdouble table[2][ROWS];

/* Magnus' formula with the numbers of Alduchov and Eskridge (1996), over water and over
 * ice, and the law of gases. */
static void
ensure_table (void)
{
	static gsize done = 0;

	if (g_once_init_enter (&done))
	{
		guint i;

		for (i = 0; i < ROWS; i++)
		{
			const gdouble kelvin = COLDEST + i / FINE;
			const gdouble t = kelvin - HUMID_ZERO;

			table[0][i] = 610.94 * lrg_det_exp (17.625 * t / (t + 243.04)) / (HUMID_STEAM * kelvin);
			table[1][i] = 611.21 * lrg_det_exp (22.587 * t / (t + 273.86)) / (HUMID_STEAM * kelvin);
		}
		g_once_init_leave (&done, 1);
	}
}

static gdouble
look_up (const gdouble *rows,
         gdouble        temperature)
{
	const gdouble at = CLAMP ((temperature - COLDEST) * FINE, 0.0, ROWS - 1.001);
	const guint   i = (guint) at;

	return rows[i] + (rows[i + 1] - rows[i]) * (at - i);
}

gdouble
_lrg_humid_over_water (gdouble temperature)
{
	ensure_table ();
	return look_up (table[0], temperature);
}

gdouble
_lrg_humid_over_ice (gdouble temperature)
{
	ensure_table ();
	return look_up (table[temperature < HUMID_ZERO ? 1 : 0], temperature);
}

gdouble
_lrg_humid_density (gdouble temperature,
                    gdouble pressure)
{
	return pressure / (HUMID_AIR * MAX (temperature, 1.0));
}

/* Chilton and Colburn (1934) */
gdouble
_lrg_humid_transfer (gdouble film,
                     gdouble density)
{
	return film / (density * HUMID_AIR_HEAT * HUMID_LEWIS_23);
}
