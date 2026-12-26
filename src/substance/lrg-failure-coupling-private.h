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
typedef struct
{
	LrgSubstance *substance;     /* ref */
	gdouble       thickness;     /* m; 0 fills the rest of what is solid */
	gdouble       gap;           /* m of air before it */
} FailureCoat;

/* All layers, from the face at the front to the back.  @name lists them so ("plaster
 * 12 mm, brick, air 40 mm, wool 60 mm"); those of `weight3d` go from the outside in, so
 * they come on both sides.  @thick: m of a panel, 0 for another shape; there
 * @hollow says whether they are a wall with nothing in it.  An array of FailureCoat,
 * empty when nothing is known. */
G_GNUC_INTERNAL
GArray * _lrg_failure_coupling_coats (LrgEntity3D *entity,
                                      const gchar *name,
                                      gdouble      thick,
                                      gboolean    *hollow);

/* The same of @words that are known already; @from_front: they go from the front to the back
 * and not from the outside in. */
G_GNUC_INTERNAL
GArray * _lrg_failure_coupling_coats_of (const gchar *words,
                                         gboolean     from_front,
                                         gdouble      thick,
                                         gboolean    *hollow);

/* what `weight3d` says, which an #LrgCondition is handed to; dry and warm without */
G_GNUC_INTERNAL
void _lrg_failure_coupling_read (LrgEntity3D  *entity,
                                 FailureState *out);

G_END_DECLS
