/* lrg-substance-pair.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstancePair: what belongs to two materials and not to one: friction,
 * wear, sticking, and which of two metals eats the other.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance.h"

G_BEGIN_DECLS

typedef struct _LrgSubstancePair LrgSubstancePair;

LRG_AVAILABLE_IN_ALL
GType lrg_substance_pair_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SUBSTANCE_PAIR (lrg_substance_pair_get_type ())

/**
 * lrg_substance_pair_ref:
 * @self: an #LrgSubstancePair
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSubstancePair * lrg_substance_pair_ref (LrgSubstancePair *self);

/**
 * lrg_substance_pair_unref:
 * @self: (nullable): an #LrgSubstancePair
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_substance_pair_unref (LrgSubstancePair *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgSubstancePair, lrg_substance_pair_unref)

/**
 * lrg_substance_pair_get_friction:
 * @self: an #LrgSubstancePair
 * @wet: 0 dry, 1 a film of water between them
 * @temperature: kelvin where they touch, %NAN for the usual one
 *
 * The number for sliding.  Without a file it is that of the one that gives way
 * first, the smaller of the two; water takes from it what each of them loses in
 * the wet.  May be called from any thread; it does not allocate.
 *
 * Returns: force along by force across
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_pair_get_friction (LrgSubstancePair *self,
                                         gdouble           wet,
                                         gdouble           temperature);

/**
 * lrg_substance_pair_get_friction_at_rest:
 * @self: an #LrgSubstancePair
 * @wet: 0 dry, 1 a film of water between them
 * @temperature: kelvin where they touch, %NAN for the usual one
 *
 * Returns: the number at which it begins to slide, not below that for sliding
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_pair_get_friction_at_rest (LrgSubstancePair *self,
                                                 gdouble           wet,
                                                 gdouble           temperature);

/**
 * lrg_substance_pair_get_wear:
 * @self: an #LrgSubstancePair
 * @second: of the second instead of the first
 *
 * Archard's law (1953): what is rubbed off goes with load and way, and against
 * hardness.  The harder of two loses less in the measure in which it is harder.
 *
 * Returns: m3 lost by newton of load and metre of way, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_pair_get_wear (LrgSubstancePair *self,
                                     gboolean          second);

/**
 * lrg_substance_pair_get_sticking:
 * @self: an #LrgSubstancePair
 *
 * The work to part two clean faces that touch everywhere (Owens and Wendt).
 * Rough faces touch in few places and hold a thousandth of it.
 *
 * Returns: J/m2, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_pair_get_sticking (LrgSubstancePair *self);

/**
 * lrg_substance_pair_get_galvanic:
 * @self: an #LrgSubstancePair
 *
 * What drives the current when both lie in sea water and touch.  Above some
 * 0.25 V the baser one is eaten fast; a large noble and a small base face make
 * it worse.
 *
 * Returns: volts; above 0 the first is eaten, below 0 the second; 0 when one of
 *   them does not conduct
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_pair_get_galvanic (LrgSubstancePair *self);

/**
 * lrg_substance_pair_get:
 * @self: an #LrgSubstancePair
 * @property: a handle; also one of a game's own
 *
 * What a file of pairs says of the two.
 *
 * Returns: the number, %NAN when no file does
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_substance_pair_get (LrgSubstancePair *self,
                                guint             property);

/**
 * lrg_substance_pair_get_source:
 * @self: an #LrgSubstancePair
 *
 * Returns: (nullable): where its friction is from, %NULL when it is worked out
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_substance_pair_get_source (LrgSubstancePair *self);

G_END_DECLS
