/* lrg-ageing-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files about time and heat share.
 */

#pragma once

#include <math.h>

#include "lrg-ageing.h"

G_BEGIN_DECLS

#define AGEING_MONTH     (LRG_YEAR / 12.0)
#define AGEING_ROOM      (293.15)         /* K */
#define AGEING_ICE       (273.15)
#define AGEING_MAX_LAWS  (32u)

/* @x within bounds; @low for what is no number */
static inline gdouble
ageing_within (gdouble x,
               gdouble low,
               gdouble high)
{
	return x >= low ? MIN (x, high) : low;
}

static inline gdouble
ageing_or (gdouble x,
           gdouble other)
{
	return isfinite (x) ? x : other;
}

/* 0 below @low, 1 above @high, smooth between */
static inline gdouble
ageing_ramp (gdouble x,
             gdouble low,
             gdouble high)
{
	const gdouble s = ageing_within ((x - low) / (high - low), 0.0, 1.0);

	return s * s * (3.0 - 2.0 * s);
}

/* the surroundings at the moments that stand for month @month; valid until the
 * climate is changed or 128 other months were asked for */
G_GNUC_INTERNAL
const LrgSurroundings * _lrg_climate_get_month (LrgClimate *self,
                                                gint64      month,
                                                guint      *out_n);
/* the same each year */
G_GNUC_INTERNAL
gboolean _lrg_climate_is_yearly (LrgClimate *self);
/* grows when something is set */
G_GNUC_INTERNAL
guint _lrg_climate_get_stamp (LrgClimate *self);

G_GNUC_INTERNAL
void _lrg_ageing_register_builtins (void);

/* What a look went through, for a map: how far things were at the ends of the
 * months, each counted from the beginning. */
typedef struct
{
	gdouble time;
	gdouble dose;        /* of the corrosion of what is bare: grows evenly */
	gdouble loss;        /* m gone where it was bare from the beginning */
	gdouble coat;        /* m gone from the outermost coat */
	gdouble creep;       /* m that rust has gone under it from a scratch */
} AgeingMark;

G_GNUC_INTERNAL
const AgeingMark * _lrg_ageing_get_marks (LrgAgeing *self,
                                          guint     *out_n);
G_GNUC_INTERNAL
void _lrg_ageing_keep_marks (LrgAgeing *self);

/* the number of a law's name, that never changes; -1 when there was no such law */
G_GNUC_INTERNAL
gint _lrg_ageing_law_get_slot (const gchar *name);
G_GNUC_INTERNAL
const gchar * _lrg_ageing_law_get_slot_name (guint slot);
/* nullable */
G_GNUC_INTERNAL
LrgAgeingLaw * _lrg_ageing_law_at (guint slot);
G_GNUC_INTERNAL
guint _lrg_ageing_law_get_generation (void);
G_GNUC_INTERNAL
gboolean _lrg_ageing_law_follows_amount (LrgAgeingLaw *self);

G_END_DECLS
