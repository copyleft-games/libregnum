/* lrg-condition-traits.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionTraits: the few numbers a condition needs of what a thing is made
 * of, asked for by the common names of the Materials epic.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgConditionAskFunc:
 * @substance: (nullable): whose number
 * @property: one of the common names, "water-capacity"
 * @temperature: K
 * @wetness: kg of water by kg of dry material
 * @rate: of loading, 1/s
 *
 * Asks a material for a number.
 *
 * Returns: the number in SI units, NaN when it is not known
 *
 * Since: 0.36
 */
typedef gdouble (*LrgConditionAskFunc) (gpointer     substance,
                                        const gchar *property,
                                        gdouble      temperature,
                                        gdouble      wetness,
                                        gdouble      rate);

typedef struct _LrgConditionTraits LrgConditionTraits;

/**
 * LrgConditionTraits:
 * @thickness: m
 * @warmth: J/(m2 K) that warm a square metre by a degree
 * @capacity: kg/m2 of liquid it holds; what is more drips
 * @spread: m2/s, how fast a full spot spreads along the surface
 * @critical: share of @capacity from which on it dries slower
 * @refusal: share of the rain and splashes that runs off at once, 0 .. 1
 * @corrosion: m of thickness lost in the first year of being damp all the time
 * @sides: how many sides dry, 1 or 2
 *
 * What a condition has to know of a material at the thickness of the thing.
 *
 * Since: 0.36
 */
struct _LrgConditionTraits
{
	gdouble thickness;
	gdouble warmth;
	gdouble capacity;
	gdouble spread;
	gdouble critical;
	gdouble refusal;
	gdouble corrosion;
	gdouble sides;
};

/**
 * lrg_condition_traits_init:
 * @traits: (out caller-allocates): the traits to fill
 * @ask: (nullable) (scope call): the material; %NULL for one of the few stand-ins
 * @substance: (nullable): handed to @ask; without @ask a name: "cotton", "wool",
 *   "waxed-cotton", "steel", "oak", "concrete", "skin"
 * @thickness: of the thing, m
 *
 * Works them out from `density`, `heat-capacity`, `water-capacity`, `water-uptake`,
 * `water-angle` and `corrosion-rate`.  What is not known counts as a dry hard stuff
 * that holds only a film of water.
 *
 * Returns: %FALSE when a stand-in of that name does not exist, and the hard stuff is
 *   taken
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_traits_init (LrgConditionTraits  *traits,
                                    LrgConditionAskFunc  ask,
                                    gpointer             substance,
                                    gdouble              thickness);

G_END_DECLS
