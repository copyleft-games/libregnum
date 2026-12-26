/* lrg-ageing-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * All that time and heat know of LrgSubstance and LrgCondition is in here.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-ageing-join.h"
#include "lrg-heating-join.h"

#define WATER_WARMTH (4186.0)

static gdouble
ask (gpointer     substance,
     const gchar *property,
     gdouble      temperature,
     gdouble      wetness,
     gdouble      rate)
{
	static const gchar * const channels[] = { "red", "green", "blue" };
	guint c;

	/* "red" is that of "color", "rust-red" that of "rust-color" */
	for (c = 0; c < 3; c++)
		if (g_str_has_suffix (property, channels[c]))
		{
			const gsize before = strlen (property) - strlen (channels[c]);
			gchar       name[64];
			gfloat      color[4];
			guint       handle;

			if ((before > 0 && property[before - 1] != '-') || before + 6 > sizeof name)
				break;
			memcpy (name, property, before);
			strcpy (name + before, "color");
			handle = lrg_substance_property_find (name);
			return handle != 0 && lrg_substance_get_color (substance, handle, color) ? (gdouble) color[c] : NAN;
		}
	return lrg_substance_ask (substance, property, temperature, wetness, rate);
}

/* The same without the water that is in the numbers. */
static gdouble
ask_dry (gpointer     substance,
         const gchar *property,
         gdouble      temperature,
         gdouble      wetness,
         gdouble      rate)
{
	const gdouble value = ask (substance, property, temperature, wetness, rate);
	gdouble       water;

	if (strcmp (property, "density") != 0 && strcmp (property, "heat-capacity") != 0)
		return value;
	water = ageing_within (ask (substance, "bound-water", temperature, 0.0, 0.0), 0.0, 10.0);
	if (property[0] == 'd')
		return value / (1.0 + water);
	return MAX (value * (1.0 + water) - water * WATER_WARMTH, 0.3 * value);
}

LrgAgeing *
lrg_ageing_new_of (LrgSubstance *substance,
                   gdouble       thickness,
                   guint         faces)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE (substance), NULL);
	return lrg_ageing_new (ask, g_object_ref (substance), g_object_unref, thickness, faces);
}

LrgHeating *
lrg_heating_new_of (LrgSubstance *substance,
                    LrgHeatShape  shape,
                    gdouble       thickness,
                    gdouble       wetness,
                    gdouble       temperature)
{
	g_return_val_if_fail (LRG_IS_SUBSTANCE (substance), NULL);
	return _lrg_heating_new_of_apart (substance, shape, thickness, wetness, temperature, NULL);
}

LrgHeating *
_lrg_heating_new_of_apart (gpointer           substance,
                           LrgHeatShape       shape,
                           gdouble            thickness,
                           gdouble            wetness,
                           gdouble            temperature,
                           LrgAgeingSettings *settings)
{
	return _lrg_heating_new_apart (ask_dry, g_object_ref (substance), g_object_unref, shape, thickness,
	                               ageing_within (wetness, 0.0, 100.0) + ageing_within (ask (substance, "bound-water", AGEING_ROOM, 0.0, 0.0), 0.0, 10.0),
	                               temperature, 0, settings);
}

LrgHeating *
_lrg_heating_new_molten (gpointer substance,
                         gdouble  thickness,
                         gdouble  temperature,
                         guint    cells)
{
	return lrg_heating_new (ask_dry, g_object_ref (substance), g_object_unref, LRG_HEAT_PLATE, thickness, 0.0, temperature, cells);
}

/* the channel @name goes from its mean to @value, its spots as they are */
static void
tell (LrgCondition      *condition,
      LrgConditionKinds *kinds,
      const gchar       *name,
      gdouble            value,
      gboolean           level)
{
	const gint number = lrg_condition_kinds_find_channel (kinds, name);
	gdouble    has;

	if (number < 0 || !isfinite (value))
		return;
	has = lrg_condition_get (condition, (guint) number);
	if (value == has)
		return;
	if (level)
		lrg_condition_set (condition, (guint) number, value);
	else
		(void) lrg_condition_add (condition, (guint) number, NULL, 0.0, (value - has) * lrg_condition_get_area (condition));
}

typedef struct
{
	LrgCondition      *condition;
	LrgConditionKinds *kinds;
	gdouble            mass;       /* kg/m2 of the thing */
} Talk;

static gdouble
get (const gchar *name,
     gpointer     user_data)
{
	const Talk    *talk = user_data;
	const gboolean wetness = strcmp (name, "wetness") == 0;
	const gint     number = lrg_condition_kinds_find_channel (talk->kinds, wetness ? LRG_CONDITION_WATER : LRG_CONDITION_TEMPERATURE);

	if (number < 0 || (wetness && talk->mass <= 0.0))
		return NAN;
	return lrg_condition_get (talk->condition, (guint) number) / (wetness ? talk->mass : 1.0);
}

void
lrg_ageing_fill_traits (LrgAgeing           *self,
                        LrgConditionTraits  *traits,
                        LrgConditionHistory *history,
                        gdouble              from,
                        gdouble              to)
{
	LrgConditionSpell spell;
	gdouble           first, slowing, damp = 4000.0 / 8766.0;

	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (traits != NULL);
	first = _lrg_ageing_get_first_year (self, &slowing);
	if (history != NULL && to > from)
	{
		lrg_condition_history_sum (history, from, to, &spell);
		if (spell.duration > 0.0)
			damp = spell.damp_time / spell.duration;
	}
	/* it counts the time that it is damp; hardly ever is hardly to be told */
	traits->corrosion = first * pow (ageing_within (damp, 0.02, 1.0), -slowing);
	traits->corrosion_power = slowing;
	/* another metal beside it, or zinc on it, which spares what is open; an open spot has
	 * to lose something for rust to go on from it */
	first = MAX (_lrg_ageing_get_spared (self), 0.02);
	traits->corrosion *= first * _lrg_ageing_get_beside (self);
	/* its own paint, how good that is, and zinc under it, against ordinary paint */
	if (lrg_ageing_get_coat (self, 0) != NULL)
		traits->creep = _lrg_ageing_get_creep_rate (self) * LRG_YEAR / (12.0 * MAX (_lrg_ageing_get_values (self)[SET_CREEP_LOSS], 1e-3) * 1e-6) *
		                _lrg_ageing_get_creep_slowed (self) / first;
}

/* kg/m2 of paint that is there: zinc under it is no layer that a condition knows */
static gdouble
coat_mass (LrgAgeing *self)
{
	gdouble mass = 0.0;
	guint   k;

	for (k = 0; k < LRG_AGEING_MAX_COATS; k++)
	{
		LrgAgeing *coat = lrg_ageing_get_coat (self, k);

		if (coat != NULL && !isfinite (lrg_ageing_ask (coat, "electrode-potential", 293.15, 0.0, 0.0)))
			mass += lrg_ageing_get_mass (coat, NULL, NULL);
	}
	return mass;
}

void
lrg_ageing_advance_condition (LrgAgeing                *self,
                              LrgCondition             *condition,
                              LrgConditionKinds        *kinds,
                              const LrgConditionTraits *traits,
                              LrgConditionHistory      *history,
                              gdouble                   shelter,
                              gdouble                   time,
                              LrgConditionFlows        *flows)
{
	LrgConditionTraits own;
	Talk               talk;
	gdouble            gone, chalked;

	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (condition != NULL);
	g_return_if_fail (LRG_IS_CONDITION_KINDS (kinds));
	g_return_if_fail (traits != NULL);
	if (!(_lrg_ageing_get_values (self)[SET_TO_CONDITION] > 0.0))
	{
		lrg_condition_advance (condition, traits, history, shelter, time, flows);
		return;
	}
	talk.condition = condition;
	talk.kinds = kinds;
	talk.mass = lrg_ageing_get_mass (self, NULL, NULL);
	chalked = coat_mass (self);
	own = *traits;
	/* it knows how warm and wet it is now, but not how it was all through ten years */
	if (time - lrg_condition_get_time (condition) <= 1.001 * 86400.0)
		_lrg_ageing_set_state (self, get ("wetness", &talk), get ("temperature", &talk));
	lrg_ageing_fill_traits (self, &own, history, lrg_condition_get_time (condition), time);
	lrg_ageing_look (self, time);
	_lrg_ageing_set_state (self, NAN, NAN);
	chalked -= coat_mass (self);
	lrg_condition_advance (condition, &own, history, shelter, time, flows);
	/* the sun and the rain take paint off evenly; from scratches rust does */
	if (chalked > 0.0)
	{
		const gdouble took = lrg_condition_wipe (condition, NULL, 0.0, chalked);

		if (flows != NULL)
			flows->washed += took;
	}
	/* what no rust took: frost, rain on marble, a file */
	gone = lrg_ageing_get_new_thickness (self) - lrg_ageing_get_thickness (self) - _lrg_ageing_get_corroded (self);
	if (gone > 0.0)
		tell (condition, kinds, LRG_CONDITION_WEAR, gone, FALSE);
	if (lrg_ageing_get_amount (self, "rot", NULL) > 0.0)
		tell (condition, kinds, LRG_CONDITION_ROT, 1.0 - _lrg_ageing_get_rot_left (self), TRUE);
}

void
lrg_heating_tell_condition (LrgHeating        *self,
                            LrgCondition      *condition,
                            LrgConditionKinds *kinds)
{
	LrgHeatBooks books;

	g_return_if_fail (LRG_IS_HEATING (self));
	g_return_if_fail (condition != NULL);
	g_return_if_fail (LRG_IS_CONDITION_KINDS (kinds));
	if (!(_lrg_ageing_settings_get_values (_lrg_heating_get_settings (self))[SET_TO_CONDITION] > 0.0))
		return;
	lrg_heating_get_books (self, &books);
	tell (condition, kinds, LRG_CONDITION_TEMPERATURE, lrg_heating_get_temperature (self, NAN), TRUE);
	tell (condition, kinds, LRG_CONDITION_WATER, books.water, FALSE);
	tell (condition, kinds, LRG_CONDITION_CHAR, _lrg_heating_get_lost (self), FALSE);
}
