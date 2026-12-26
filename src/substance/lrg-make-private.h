/* lrg-make-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What grain, layers, joints, straps and changes share: numbers that are kept
 * within bounds, and a plate that sounds when a force acts on it.
 */

#pragma once

#include <glib.h>
#include <math.h>

#include "lrg-stuff.h"
#include "lrg-substance-library.h"
#include "lrg-sounding-plate.h"
#include "../air/lrg-air-pulse.h"

G_BEGIN_DECLS

#define MAKE_GRAVITY (9.80665)

/* @x within bounds; @low for what is no number */
static inline gdouble
make_within (gdouble x,
             gdouble low,
             gdouble high)
{
	return x >= low ? MIN (x, high) : low;
}

static inline gdouble
make_length (const gdouble *v)
{
	return sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

G_GNUC_UNUSED static inline guint64
make_random (guint64 *state)
{
	guint64 z = (*state += G_GUINT64_CONSTANT (0x9e3779b97f4a7c15));

	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	return z ^ (z >> 31);
}

/* 0 up to 1 */
G_GNUC_UNUSED static inline gdouble
make_unit (guint64 *state)
{
	return (gdouble) (make_random (state) >> 11) * (1.0 / 9007199254740992.0);
}

/* How long something holds a load that is @share of what it holds in a test of
 * five minutes, when each ten times longer costs it @decade of its strength.
 * For wood @decade is 0.063 (Gerhards 1977). */
static inline gdouble
make_time_to_fail (gdouble share,
                   gdouble decade)
{
	const gdouble power = (1.0 - share) / MAX (decade, 1e-6);

	return power > 300.0 ? HUGE_VAL : 300.0 * pow (10.0, MAX (power, -300.0));
}

/* ==== lrg-layers.c, lrg-stuff.c ==== */

/* What is behind a name: that of the finder, or of the library; NULL: nothing. */
G_GNUC_INTERNAL gpointer _lrg_layers_find       (const gchar         *name,
                                                 LrgSubstanceAskFunc *out_ask,
                                                 GDestroyNotify      *out_release);
/* the same from @library, NULL: the default one */
G_GNUC_INTERNAL gpointer _lrg_layers_find_in    (LrgSubstanceLibrary *library,
                                                 const gchar         *name,
                                                 LrgSubstanceAskFunc *out_ask,
                                                 GDestroyNotify      *out_release);
/* a liquid, which layers may be filled with */
G_GNUC_INTERNAL gpointer _lrg_layers_find_liquid (const gchar         *name,
                                                  LrgSubstanceAskFunc *out_ask,
                                                  GDestroyNotify      *out_release);
G_GNUC_INTERNAL gdouble  _lrg_stuff_ask_at      (const LrgStuff      *self,
                                                 const gchar         *property,
                                                 gdouble              temperature,
                                                 gdouble              wetness,
                                                 gdouble              rate);
/* whether the theory of layers says it, and not a mean of its parts */
G_GNUC_INTERNAL gboolean _lrg_laminate_works_out (const gchar        *property);
/* the number as it is by that at 20 degrees Celsius, dry and slow; 1: not known */
G_GNUC_INTERNAL gdouble  _lrg_stuff_get_change  (const LrgStuff      *self,
                                                 const gchar         *property);

/* ==== lrg-sounding-plate.c ==== */

/* What rings: the notes of a plate and how they move just now. */
typedef struct _MakeVoice MakeVoice;

G_GNUC_INTERNAL MakeVoice * _lrg_make_voice_new    (const LrgSoundingPlate *plate);
G_GNUC_INTERNAL MakeVoice * _lrg_make_voice_copy   (const MakeVoice        *self);
G_GNUC_INTERNAL void        _lrg_make_voice_free   (MakeVoice              *self);
/* adds what is heard 1 m away while @force acts, in N at LRG_AIR_PULSE_RATE;
 * NULL: nothing does.  It goes on ringing from call to call. */
G_GNUC_INTERNAL void        _lrg_make_voice_run    (MakeVoice              *self,
                                                    const gdouble          *force,
                                                    guint                   n_samples,
                                                    gdouble                *out);
/* Pa 1 m away it would still be heard with */
G_GNUC_INTERNAL gdouble     _lrg_make_voice_level  (const MakeVoice        *self);

G_END_DECLS
