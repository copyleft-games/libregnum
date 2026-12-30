/* lrg-ground-grain.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Pictures of the grain of soils, worked out and not read from files.  Not installed.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

#define GRAIN_SIZE  (512)       /* texels along a side */
#define GRAIN_SLOPE (2.0f)      /* the steepest that it can tell */

typedef enum
{
	GRAIN_SAND,
	GRAIN_GRAVEL,
	GRAIN_CRUMBS,
	GRAIN_SMEAR,
	GRAIN_SNOW,
	GRAIN_CLODS,
	N_GRAINS
} Grain;

/* Fills GRAIN_SIZE squared pixels of 4 bytes: slope along x and along z, height, how light
 * it is.  Its sides fit to each other. */
G_GNUC_INTERNAL void _lrg_ground_make_grain (Grain   grain,
                                             guint8 *pixels);

/* Starts to make all of them beside the program, once; costs nothing after that. */
G_GNUC_INTERNAL void _lrg_ground_begin_grains (void);
/* One of them, waited for.  It stays. */
G_GNUC_INTERNAL const guint8 * _lrg_ground_wait_grain (Grain grain);

/* m that a side of the picture is */
G_GNUC_INTERNAL gfloat _lrg_ground_get_grain_side (Grain grain);

G_END_DECLS
