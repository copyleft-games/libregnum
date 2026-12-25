/* lrg-failure-coupling-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that panels know of the rest of the epic: which material a thing is made of, and
 * what it has been through.
 */

#pragma once

#include "lrg-failure.h"
#include "lrg-substance.h"
#include "../world3d/lrg-entity3d.h"

G_BEGIN_DECLS

typedef struct
{
	gdouble lost;                /* m that rust and wear took */
	gdouble temperature;         /* K */
	gdouble wetness;             /* kg/kg */
} FailureState;

/* The material of the library that is called so; without a name that which the
 * `weight3d` of the entity is made of, of several layers the thickest.  Its own words
 * are kept in @known, so that asking each step costs nothing.  Nullable. */
G_GNUC_INTERNAL
LrgSubstance * _lrg_failure_coupling_find (LrgEntity3D  *entity,
                                           const gchar  *name,
                                           gchar       **known,
                                           LrgSubstance *before);
/* what `weight3d` says, which an #LrgCondition is handed to; dry and warm without */
G_GNUC_INTERNAL
void _lrg_failure_coupling_read (LrgEntity3D  *entity,
                                 FailureState *out);

G_END_DECLS
