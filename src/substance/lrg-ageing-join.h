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
 * lrg_ageing_fill_traits:
 * @self: an #LrgAgeing of a metal
 * @traits: (inout): what its condition goes by
 * @history: (nullable): the weather its condition has
 * @from: s, of @history
 * @to: s
 *
 * How fast it rusts is said by its material and its climate (ISO 9223, by salt, sulphur
 * and warmth); where on its face the rust is, how it creeps under paint and runs down,
 * by its #LrgCondition.  This sets how fast the condition rusts so that a bare spot of
 * it loses in a year, damp as often as between @from and @to, what this thing would.  Paint
 * and zinc on @self say how fast rust goes under the paint (#LrgConditionTraits.creep).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_fill_traits (LrgAgeing           *self,
                             LrgConditionTraits  *traits,
                             LrgConditionHistory *history,
                             gdouble              from,
                             gdouble              to);

/**
 * lrg_ageing_advance_condition:
 * @self: an #LrgAgeing
 * @condition: that of the same thing
 * @kinds: the kinds @condition was made with
 * @traits: what it is made of
 * @history: (nullable): what its place was like
 * @shelter: share of the rain that is kept off it, 0 to 1
 * @time: until when, for both; seconds
 * @flows: (out) (optional): what came and went
 *
 * lrg_condition_advance() of a thing that ages.  In steps of up to a day how wet and warm
 * it is goes from the condition to @self; over longer ones its climate counts.  How fast it rusts (lrg_ageing_fill_traits()) and how much of its
 * paint has chalked away, its rot and what else is gone of it go back.  How thick it
 * still is, spot by spot, lrg_condition_get_thickness() knows from then on.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_advance_condition (LrgAgeing                *self,
                                   LrgCondition             *condition,
                                   LrgConditionKinds        *kinds,
                                   const LrgConditionTraits *traits,
                                   LrgConditionHistory      *history,
                                   gdouble                   shelter,
                                   gdouble                   time,
                                   LrgConditionFlows        *flows);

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
