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

/**
 * LrgSubstanceAskFunc:
 * @substance: whom to ask
 * @property: a name of the registry
 * @temperature: kelvin, %NAN for the usual one
 * @wetness: kg of water by kg of dry material, %NAN for dry
 * @rate: strain by second, %NAN or 0 for slow
 *
 * How the modules ask for a number; lrg_substance_ask() is one.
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
