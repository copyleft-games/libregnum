/* lrg-liquid-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the parts of the liquid module ask of the numbers they are given.
 * Private.
 */

#pragma once

#include <math.h>

#include "lrg-liquid.h"
#include "lrg-liquid-field.h"

G_BEGIN_DECLS

/* A copy of @liquid, or water for NULL, whose numbers can be worked with: each
 * that is none, or that no liquid has, is water's, with a warning. */
G_GNUC_INTERNAL LrgLiquid * _lrg_liquid_copy_checked (const LrgLiquid *liquid);

/* lrg_liquid_boil_rate() without losing what a short step adds to a number of
 * hundreds. */
G_GNUC_INTERNAL gdouble     _lrg_liquid_boil         (const LrgLiquid *self,
                                                      gdouble          mass,
                                                      gdouble         *temperature,
                                                      gdouble          power,
                                                      gdouble          pressure,
                                                      gdouble          dt);

/* @cell, or the smallest larger one with which a box of @size is one
 * lrg_liquid_particles_new() can make. */
G_GNUC_INTERNAL gfloat      _lrg_liquid_particles_fit_cell (const gfloat *size,
                                                            gfloat        cell);

struct _LrgLiquidBubbles;

/* The fire that lrg_liquid_bubbles_set_boiling() lit is elsewhere, or hotter;
 * what is over it stays as warm as it is. */
G_GNUC_INTERNAL void        _lrg_liquid_bubbles_move_fire (struct _LrgLiquidBubbles *self,
                                                           const gfloat             *point);
G_GNUC_INTERNAL void        _lrg_liquid_bubbles_set_power (struct _LrgLiquidBubbles *self,
                                                           gdouble                   power);

/* What a field was told that something takes of it. */
typedef struct
{
	LrgLiquidField *field;       /* not owned; NULL for none */
	gfloat          last[3];     /* where */
	gfloat          radius;
	gdouble         volume;      /* m3 */
} LiquidRoom;

/* Tells @field that something of @radius takes @volume at @at now and pushes with @impulse
 * (may be NULL), and the one it was in before that it does no more. */
G_GNUC_INTERNAL void        _lrg_liquid_room_tell  (LiquidRoom     *self,
                                                    LrgLiquidField *field,
                                                    const gfloat   *at,
                                                    gfloat          radius,
                                                    const gfloat   *impulse,
                                                    gdouble         volume);
G_GNUC_INTERNAL void        _lrg_liquid_room_leave (LiquidRoom     *self);

/* FALSE when one of the three is not finite. */
static inline gboolean
liquid_is_finite3 (const gfloat *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

/* The cell a coordinate is in, held to @lo and @hi before it becomes a whole
 * number, as one outside the range of those is anything. */
static inline gint
liquid_cell (gdouble x,
             gint    lo,
             gint    hi)
{
	if (!(x > (gdouble) lo))
		return lo;
	if (x >= (gdouble) hi)
		return hi;
	return (gint) floor (x);
}

G_END_DECLS
