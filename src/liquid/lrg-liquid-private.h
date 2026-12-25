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
#include "lrg-liquid-matter.h"

G_BEGIN_DECLS

/* A copy of @liquid, or water for NULL, whose numbers can be worked with: each
 * that is none, or that no liquid has, is water's, with a warning. */
G_GNUC_INTERNAL LrgLiquid * _lrg_liquid_copy_checked (const LrgLiquid *liquid);

/* A copy whose numbers can be worked with. */
G_GNUC_INTERNAL LrgLiquidMatter * _lrg_liquid_matter_copy_checked (const LrgLiquidMatter *matter);

/* The exponent of Richardson and Zaki (1954) by the Reynolds number of one
 * grain or drop. */
static inline gfloat
_lrg_liquid_crowd_power (gdouble re)
{
	return (gfloat) (re < 0.2 ? 4.65 : re < 1.0 ? 4.35 * pow (re, -0.03) : re < 500.0 ? 4.45 * pow (re, -0.1) : 2.39);
}

/* How fast grains sink in what is @density heavy and @viscosity thick with
 * @concentration of them in it: Ferguson and Church (2004), who go from Stokes
 * to a constant drag, here 0.44, in one formula. */
static inline gfloat
_lrg_liquid_grain_speed (const LrgLiquidMatter *self,
                         gfloat                 density,
                         gfloat                 viscosity,
                         gfloat                 concentration,
                         gfloat                 gravity)
{
	const gfloat excess = (self->density - density) / density * gravity;
	const gfloat nu = MAX (viscosity, 1e-7f) / density;
	const gfloat d = self->diameter;
	const gfloat share = MAX (concentration, 0.0f) / self->density;
	const gfloat room = 1.0f - share / self->packing;
	gfloat       alone;

	if (d <= 0.0f || room <= 0.0f || excess == 0.0f)
		return 0.0f;
	alone = excess * d * d / (18.0f * nu + sqrtf (0.75f * 0.44f * fabsf (excess) * d * d * d));
	return alone * powf (1.0f - share, _lrg_liquid_crowd_power (fabsf (alone) * d / nu)) * MIN (1.0f, 4.0f * room);
}

/* Nothing is thicker than this, 10^6 Pa s: what has set keeps its shape for as
 * long as a game looks at it. */
#define LIQUID_LOG_HARD (13.815510558)

/* The natural logarithm of the viscosity at a temperature, set or not. */
G_GNUC_INTERNAL gdouble     _lrg_liquid_log_viscosity (const LrgLiquid *self,
                                                       gdouble          temperature);
G_GNUC_INTERNAL gdouble     _lrg_liquid_density_at    (const LrgLiquid *self,
                                                       gdouble          temperature);

/* How two liquids of a family thicken each other, into three numbers; TRUE
 * when it is @self whose share they are of.  And what is added to the mean of
 * the logarithms for a share of it by mass and the logarithm of how much
 * thicker it is than the other. */
G_GNUC_INTERNAL gboolean    _lrg_liquid_get_pair     (const LrgLiquid *self,
                                                      const LrgLiquid *other,
                                                      gfloat          *out);
G_GNUC_INTERNAL gdouble     _lrg_liquid_blend_extra  (const gfloat    *pair,
                                                      gdouble          share,
                                                      gdouble          log_ratio);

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

/* The heat of a liquid as the temperature it would have if it did not set, so
 * that what melting takes is in it, and back. */
static inline gfloat
_lrg_liquid_heat_of (const LrgLiquid *self,
                     gfloat           temperature)
{
	if (self->freezing_point <= 0.0f || temperature >= self->freezing_point)
		return temperature;
	return temperature - self->fusion_heat / self->heat_capacity *
	                     MIN ((self->freezing_point - temperature) / self->freezing_range, 1.0f);
}

static inline gfloat
_lrg_liquid_temperature_of (const LrgLiquid *self,
                            gfloat           heat)
{
	const gfloat below = self->freezing_point - heat;
	const gfloat fusion = self->fusion_heat / self->heat_capacity;

	if (self->freezing_point <= 0.0f || below <= 0.0f)
		return heat;
	return below >= self->freezing_range + fusion ? heat + fusion
	                                              : self->freezing_point - below * self->freezing_range / (self->freezing_range + fusion);
}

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
