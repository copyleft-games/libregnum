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
#include "lrg-substance-ask.h"

G_BEGIN_DECLS

typedef struct _LrgConditionTraits LrgConditionTraits;

/**
 * LrgConditionTraits:
 * @thickness: m
 * @warmth: J/(m2 K) that warm a square metre by a degree
 * @capacity: kg/m2 of water it takes in, beyond what it has in a dry room
 * @uptake: kg/(m2 s^1/2), how fast that goes in: its sorptivity
 * @film: kg/m2 that stay on an upright face
 * @puddle: kg/m2 that stand on a level one before they run over the rim
 * @spread: m2/s, how fast a full spot spreads inside, along the surface
 * @climb: m, how high it climbs in it against its weight; the smaller, the faster it
 *   sinks.  0 for so high that the weight does nothing
 * @critical: share of @capacity from which on it dries slower
 * @corrosion: m of thickness lost in the first year of being damp all the time
 * @corrosion_power: of the years, with which that goes on (ISO 9224)
 * @sides: how many sides dry, 1 or 2
 * @creep: how much faster rust goes under its paint than "rust-creep" of
 *   #LrgConditionSettings has it: 1 as fast, 0 not at all, 0.35 over zinc
 *
 * What a condition has to know of a material at the thickness of the thing.
 *
 * Since: 0.37
 */
struct _LrgConditionTraits
{
	gdouble thickness;
	gdouble warmth;
	gdouble capacity;
	gdouble uptake;
	gdouble film;
	gdouble puddle;
	gdouble spread;
	gdouble climb;
	gdouble critical;
	gdouble corrosion;
	gdouble corrosion_power;
	gdouble sides;
	gdouble creep;
};

/**
 * lrg_condition_traits_init:
 * @traits: (out caller-allocates): the traits to fill
 * @ask: (nullable) (scope call): the material, lrg_substance_ask() for an
 *   #LrgSubstance; %NULL for one of the library by its name
 * @substance: (nullable): handed to @ask; without @ask a name: "cotton", "mild-steel"
 * @thickness: of the thing, m
 *
 * Works them out from `density`, `heat-capacity`, `water-capacity`, `water-uptake`,
 * `water-angle`, `corrosion-rate` and, where somebody knows it, `corrosion-slowing`.
 * What is not known counts as a dry hard stuff on which only a film of water stays.
 *
 * Returns: %FALSE when the library has no material of that name, and the hard stuff
 *   is taken
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_traits_init (LrgConditionTraits  *traits,
                                    LrgSubstanceAskFunc  ask,
                                    gpointer             substance,
                                    gdouble              thickness);

G_END_DECLS
