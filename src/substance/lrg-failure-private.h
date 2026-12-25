/* lrg-failure-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <math.h>

#include "lrg-failure.h"

G_BEGIN_DECLS

typedef struct
{
	const gchar    *name;
	LrgFailureFunc  func;
} FailureBuiltin;

/* the ways the engine comes with, NULL-terminated */
G_GNUC_INTERNAL
const FailureBuiltin * _lrg_failure_get_builtins (void);

/* What the next layer that is struck on this thread looks like after it, whatever the
 * laws of failure say: two that strike each other were worked out together.  NULL: they
 * say it again. */
G_GNUC_INTERNAL
void _lrg_failure_give (const LrgFailureMark *mark);

/* a number that is one, within bounds */
static inline gdouble
failure_sane (gdouble value,
              gdouble low,
              gdouble high)
{
	return value >= low ? MIN (value, high) : low;      /* NaN: low */
}

static inline guint64
failure_random (guint64 *state)
{
	guint64 z = (*state += G_GUINT64_CONSTANT (0x9e3779b97f4a7c15));

	z = (z ^ (z >> 30)) * G_GUINT64_CONSTANT (0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * G_GUINT64_CONSTANT (0x94d049bb133111eb);
	return z ^ (z >> 31);
}

/* 0 .. 1 */
static inline gdouble
failure_unit (guint64 *state)
{
	return (gdouble) (failure_random (state) >> 11) * (1.0 / 9007199254740992.0);
}

G_END_DECLS
