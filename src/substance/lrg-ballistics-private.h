/* lrg-ballistics-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <math.h>

#include "lrg-ballistics.h"
#include "lrg-failure-private.h"
#include "../core/lrg-detmath-private.h"

G_BEGIN_DECLS

/* the order of the table in lrg-ballistics.c */
typedef enum
{
	BALLISTICS_STABILITY,
	BALLISTICS_DAMPING,
	BALLISTICS_LAUNCH,
	BALLISTICS_WORN_LAUNCH,
	BALLISTICS_SIDE_DRAG,
	BALLISTICS_SCATTER,
	BALLISTICS_SLANT,
	BALLISTICS_PUSH_ARM,
	BALLISTICS_OVERTURN,
	BALLISTICS_LIFT,
	BALLISTICS_NOSE_FREE,
	BALLISTICS_PLANING,
	BALLISTICS_RUBS,
	BALLISTICS_BEARS,
	BALLISTICS_STONE,
	BALLISTICS_STONE_POWER,
	BALLISTICS_BREAKS_AT,
	BALLISTICS_BREAKS_ALL,
	BALLISTICS_CONTACT_ARM,
	BALLISTICS_ASIDE,
	BALLISTICS_FRAGMENTS,
	BALLISTICS_FRAGMENT_SPEED,
	BALLISTICS_FRAGMENT_RISE,
	BALLISTICS_BOUNCES,
	BALLISTICS_WHINES_FROM,
	N_BALLISTICS
} BallisticsK;

#define BALLISTICS_PART "ballistics"

G_GNUC_INTERNAL
gdouble _lrg_ballistics_k      (const LrgBallistics *self,
                                BallisticsK          k);
G_GNUC_INTERNAL
gdouble _lrg_ballistics_factor (const LrgBallistics *self);
/* tells LrgSubstanceParts its settings; from its own table of parts */
G_GNUC_INTERNAL
void    _lrg_ballistics_know   (void);

/* ---- laws a game may add or replace: a list that never changes once it is out ---- */

typedef struct
{
	gint            ref_count;
	gchar          *name;
	GCallback       func;
	gpointer        user_data;
	GDestroyNotify  destroy;
} BallisticsLaw;

typedef struct
{
	GMutex     lock;
	GPtrArray *laws;         /* BallisticsLaw, the last one is asked first; or NULL */
} BallisticsLaws;

G_GNUC_INTERNAL
GPtrArray *_lrg_ballistics_laws_ref     (BallisticsLaws *self);
/* without @func the one of that name goes; whether there was one */
G_GNUC_INTERNAL
gboolean   _lrg_ballistics_laws_put     (BallisticsLaws *self,
                                         const gchar    *name,
                                         GCallback       func,
                                         gpointer        user_data,
                                         GDestroyNotify  destroy);
G_GNUC_INTERNAL
gchar    **_lrg_ballistics_laws_list    (BallisticsLaws *self,
                                         const gchar    *own);

/* ---- vectors ---- */

static inline gdouble
flight_dot (const gdouble *a,
            const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
flight_cross (const gdouble *a,
              const gdouble *b,
              gdouble       *out)
{
	const gdouble x = a[1] * b[2] - a[2] * b[1];
	const gdouble y = a[2] * b[0] - a[0] * b[2];
	const gdouble z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static inline gboolean
flight_unit (gdouble *v)
{
	const gdouble length = sqrt (flight_dot (v, v));

	if (!(length > 1e-150) || !isfinite (length))
		return FALSE;
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
	return TRUE;
}

/* two unit vectors across @way, so that x, y, @way are right-handed */
static inline void
flight_across (const gdouble *way,
               gdouble       *x,
               gdouble       *y)
{
	/* level, and up, wherever that is not along the way itself */
	const gdouble up[3] = { 0.0, fabs (way[1]) < 0.999 ? 1.0 : 0.0, fabs (way[1]) < 0.999 ? 0.0 : 1.0 };

	flight_cross (up, way, x);
	(void) flight_unit (x);
	flight_cross (way, x, y);
}

/* turned by @angle about the unit vector @axis */
static inline void
flight_rotate (gdouble       *v,
               const gdouble *axis,
               gdouble        angle)
{
	const gdouble s = lrg_det_sin (angle);
	const gdouble c = lrg_det_cos (angle);
	const gdouble along = flight_dot (v, axis) * (1.0 - c);
	gdouble       side[3];
	guint         k;

	flight_cross (axis, v, side);
	for (k = 0; k < 3; k++)
		v[k] = v[k] * c + side[k] * s + axis[k] * along;
}

/* some 0 in the mean, 1 in its spread, never more than 3 */
static inline gdouble
flight_gauss (guint64 *luck)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < 12; i++)
		sum += failure_unit (luck);
	return CLAMP (sum - 6.0, -3.0, 3.0);
}

G_END_DECLS
