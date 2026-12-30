/* lrg-ground-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-ground.h"

G_BEGIN_DECLS

/* A rectangle on the ground: its middle, where its length points, half its sides */
typedef struct
{
	gdouble x;
	gdouble z;
	gdouble c;
	gdouble s;
	gdouble half[2];
} LrgGroundPrint;

/* m, how high the ground would be at a place if @pressure stood on it over @foot */
G_GNUC_INTERNAL gdouble _lrg_ground_get_pressed (LrgGround            *self,
                                                 gdouble               x,
                                                 gdouble               z,
                                                 const LrgGroundPrint *foot,
                                                 gdouble               pressure);

/* Presses all of @strip as if @foot had stood everywhere in it; what goes out goes to its
 * long sides.  Returns J. */
G_GNUC_INTERNAL gdouble _lrg_ground_press_strip (LrgGround            *self,
                                                 const LrgGroundPrint *strip,
                                                 const LrgGroundPrint *foot,
                                                 gdouble               pressure);

/* Takes @thickness off the top within @from and lays it down within @to.  Returns kg. */
G_GNUC_INTERNAL gdouble _lrg_ground_throw (LrgGround            *self,
                                           const LrgGroundPrint *from,
                                           const LrgGroundPrint *to,
                                           gdouble               thickness);

/* The tops of @n_x by @n_z columns, row by row */
G_GNUC_INTERNAL void _lrg_ground_get_tops (LrgGround *self,
                                           gint       x,
                                           gint       z,
                                           guint      n_x,
                                           guint      n_z,
                                           gfloat    *out);

/* The soil that is @depth below the top of the nearest column, G_MAXUINT: the firm floor */
G_GNUC_INTERNAL guint _lrg_ground_get_soil_at (LrgGround *self,
                                               gdouble    x,
                                               gdouble    z,
                                               gdouble    depth);

G_END_DECLS
