/* lrg-substance-ask.h
 *
 * Copyright 2026 Zach Podbielniak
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
 * @substance: (nullable): what the function belongs to
 * @property: a common name: "density", "yield-strength", "melting-point"
 * @temperature: in kelvin
 * @wetness: kg of water by kg of dry material
 * @rate: of loading, 1/s
 *
 * Tells a number of a material in some state, in SI units.
 *
 * Returns: the number, %NAN when it is not known
 *
 * Since: 0.36
 */
typedef gdouble (*LrgSubstanceAskFunc) (gpointer     substance,
                                        const gchar *property,
                                        gdouble      temperature,
                                        gdouble      wetness,
                                        gdouble      rate);

G_END_DECLS
