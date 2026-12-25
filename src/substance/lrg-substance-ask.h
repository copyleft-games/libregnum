/* lrg-substance-ask.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How the parts of the engine ask what a thing is made of, by the common names
 * of docs/epics/materials.org, without knowing who answers.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/* for headers that had a copy of their own */
#define LRG_SUBSTANCE_ASK_FUNC

/**
 * LrgSubstanceAskFunc:
 * @substance: whom to ask
 * @property: a name of the registry
 * @temperature: kelvin, %NAN for the usual one (293.15: ice answers as
 *   just below melting)
 * @wetness: kg of water by kg of the thing as it is in a dry room, %NAN for 0
 * @rate: strain by second, %NAN or 0 for slow
 *
 * How the modules ask for a number; lrg_substance_ask() is one, and tests bring their
 * own.  This file is the only place that says it: the parts of the engine include it.
 *
 * All of them mean the same by a state:
 *
 * - @wetness counts from "as dry as things get in a room" (20 C, 65 % humidity), not
 *   from bone dry: wood has its 12 % of water at 0, and `density`, strengths and
 *   `heat-capacity` are those of the handbooks.  `water-capacity` and `swelling` count
 *   from there too.  Who needs the water that is there at 0 asks for `bound-water`.
 * - Water by square metre (a shirt, a spot of a wall) is wetness times `density` times
 *   the thickness it is in.  What lies on a surface as drops or a film is no wetness
 *   until it has gone in.
 * - A mass is that of the dry thing times (1 + @wetness).
 *
 * Returns: the number in the unit of the registry, %NAN when it is not known
 *
 * Since: 0.36
 */
typedef gdouble (*LrgSubstanceAskFunc) (gpointer     substance,
                                        const gchar *property,
                                        gdouble      temperature,
                                        gdouble      wetness,
                                        gdouble      rate);

G_END_DECLS
