/* lrg-ageing-join.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Aged and heated things of an #LrgSubstance, and what became of them told to the
 * #LrgCondition of a thing.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ageing.h"
#include "lrg-condition.h"
#include "lrg-heating.h"
#include "lrg-substance.h"

G_BEGIN_DECLS

/**
 * lrg_ageing_new_of:
 * @substance: (transfer none): what it is made of
 * @thickness: of the thing in metres
 * @faces: from how many sides it is attacked, 1 or 2
 *
 * lrg_ageing_new() for a material; colours are those of the material and of its rust.
 *
 * Returns: (transfer full): a new #LrgAgeing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAgeing * lrg_ageing_new_of (LrgSubstance *substance,
                               gdouble       thickness,
                               guint         faces);

/**
 * lrg_heating_new_of:
 * @substance: (transfer none): what it is made of
 * @shape: a plate, a bar or a ball
 * @thickness: of the plate, or the diameter, in metres
 * @wetness: kg of water by kg of dry material, more than it usually has
 * @temperature: it has now, in kelvin
 *
 * lrg_heating_new() for a material.  The water that its numbers are for
 * ("bound-water", 12 % in wood as it is in a room) is taken out of them and put into
 * it as water, which has to boil off.
 *
 * Returns: (transfer full): a new #LrgHeating
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHeating * lrg_heating_new_of (LrgSubstance *substance,
                                 LrgHeatShape  shape,
                                 gdouble       thickness,
                                 gdouble       wetness,
                                 gdouble       temperature);

/**
 * lrg_ageing_prepare_kinds:
 * @kinds: what can be said of things
 *
 * Takes the simple rust of #LrgCondition out of the channel "rust", for things whose
 * rust an #LrgAgeing works out: both at once would rust them twice.  Do it before
 * things are made.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_prepare_kinds (LrgConditionKinds *kinds);

/**
 * lrg_ageing_tell_condition:
 * @self: an #LrgAgeing
 * @condition: that of the same thing, up to date
 * @kinds: the kinds @condition was made with
 * @time: seconds since the first of January of the year 0
 *
 * lrg_ageing_exchange() with a condition: how wet and warm the thing is counts from
 * the last look on, and what the time did is written to "rust", "wear" and "rot".
 * Rust is added evenly: spots it has stay.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_tell_condition (LrgAgeing         *self,
                                LrgCondition      *condition,
                                LrgConditionKinds *kinds,
                                gdouble            time);

/**
 * lrg_heating_tell_condition:
 * @self: an #LrgHeating of a plate
 * @condition: that of the same thing
 * @kinds: the kinds @condition was made with
 *
 * After a fire or while it goes on: "temperature", "water", and "char" for all that
 * can carry no more.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_heating_tell_condition (LrgHeating        *self,
                                 LrgCondition      *condition,
                                 LrgConditionKinds *kinds);

G_END_DECLS
