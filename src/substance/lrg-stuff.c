/* lrg-stuff.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStuff.
 */

#include "config.h"

#include <math.h>

#include "lrg-stuff.h"

typedef struct
{
	gatomicrefcount     refs;
	LrgSubstanceAskFunc ask;
	gpointer            substance;
	GDestroyNotify      destroy;
} Source;

typedef struct
{
	GQuark  name;
	gdouble value;
} Number;

struct _LrgStuff
{
	Source  *source;                /* shared by copies; NULL: only @numbers */
	GArray  *numbers;               /* Number; NULL: none */
	gdouble  temperature;
	gdouble  wetness;
	gdouble  loss;
	gdouble  rate;
};

static LrgStuffFindFunc finder;
static gpointer         finder_data;
static GDestroyNotify   finder_destroy;

G_DEFINE_BOXED_TYPE (LrgStuff, lrg_stuff, lrg_stuff_copy, lrg_stuff_free)

LrgStuff *
lrg_stuff_new (void)
{
	LrgStuff *self = g_new0 (LrgStuff, 1);

	self->temperature = 293.15;
	return self;
}

LrgStuff *
lrg_stuff_new_asking (LrgSubstanceAskFunc ask,
                      gpointer            substance,
                      GDestroyNotify      destroy)
{
	LrgStuff *self = lrg_stuff_new ();

	if (ask != NULL)
	{
		self->source = g_new0 (Source, 1);
		g_atomic_ref_count_init (&self->source->refs);
		self->source->ask = ask;
		self->source->substance = substance;
		self->source->destroy = destroy;
	}
	return self;
}

LrgStuff *
lrg_stuff_copy (const LrgStuff *self)
{
	LrgStuff *copy;

	g_return_val_if_fail (self != NULL, NULL);
	copy = g_new (LrgStuff, 1);
	*copy = *self;
	if (copy->source != NULL)
		g_atomic_ref_count_inc (&copy->source->refs);
	if (copy->numbers != NULL)
		copy->numbers = g_array_copy (self->numbers);
	return copy;
}

void
lrg_stuff_free (LrgStuff *self)
{
	if (self == NULL)
		return;
	if (self->source != NULL && g_atomic_ref_count_dec (&self->source->refs))
	{
		if (self->source->destroy != NULL)
			self->source->destroy (self->source->substance);
		g_free (self->source);
	}
	g_clear_pointer (&self->numbers, g_array_unref);
	g_free (self);
}

void
lrg_stuff_set_number (LrgStuff    *self,
                      const gchar *property,
                      gdouble      value)
{
	Number number;
	guint  i;

	g_return_if_fail (self != NULL && property != NULL);
	number.name = g_quark_from_string (property);
	number.value = value;
	if (self->numbers == NULL)
		self->numbers = g_array_new (FALSE, FALSE, sizeof (Number));
	for (i = 0; i < self->numbers->len; i++)
		if (g_array_index (self->numbers, Number, i).name == number.name)
		{
			if (isfinite (value))
				g_array_index (self->numbers, Number, i).value = value;
			else
				g_array_remove_index_fast (self->numbers, i);
			return;
		}
	if (isfinite (value))
		g_array_append_val (self->numbers, number);
}

gdouble
lrg_stuff_ask (const LrgStuff *self,
               const gchar    *property)
{
	guint i;

	g_return_val_if_fail (self != NULL && property != NULL, NAN);
	if (self->numbers != NULL)
	{
		const GQuark name = g_quark_try_string (property);

		for (i = 0; name != 0 && i < self->numbers->len; i++)
			if (g_array_index (self->numbers, Number, i).name == name)
				return g_array_index (self->numbers, Number, i).value;
	}
	return self->source != NULL ? self->source->ask (self->source->substance, property, self->temperature, self->wetness, self->rate) : NAN;
}

gdouble
lrg_stuff_ask_or (const LrgStuff *self,
                  const gchar    *property,
                  gdouble         otherwise)
{
	const gdouble value = self != NULL ? lrg_stuff_ask (self, property) : NAN;

	return isfinite (value) ? value : otherwise;
}

void
lrg_stuff_set_state (LrgStuff *self,
                     gdouble   temperature,
                     gdouble   wetness,
                     gdouble   loss)
{
	g_return_if_fail (self != NULL);
	if (isfinite (temperature) && temperature >= 0.0)
		self->temperature = temperature;
	if (isfinite (wetness) && wetness >= 0.0)
		self->wetness = wetness;
	if (isfinite (loss) && loss >= 0.0)
		self->loss = loss;
}

void
lrg_stuff_get_state (const LrgStuff *self,
                     gdouble        *out_temperature,
                     gdouble        *out_wetness,
                     gdouble        *out_loss)
{
	g_return_if_fail (self != NULL);
	if (out_temperature != NULL)
		*out_temperature = self->temperature;
	if (out_wetness != NULL)
		*out_wetness = self->wetness;
	if (out_loss != NULL)
		*out_loss = self->loss;
}

void
lrg_stuff_set_rate (LrgStuff *self,
                    gdouble   rate)
{
	g_return_if_fail (self != NULL);
	if (isfinite (rate) && rate >= 0.0)
		self->rate = rate;
}

void
lrg_stuff_set_finder (LrgStuffFindFunc find,
                      gpointer         user_data,
                      GDestroyNotify   destroy)
{
	if (finder_destroy != NULL)
		finder_destroy (finder_data);
	finder = find;
	finder_data = user_data;
	finder_destroy = destroy;
}

LrgStuff *
lrg_stuff_find (const gchar *name)
{
	return name != NULL && *name != '\0' && finder != NULL ? finder (name, finder_data) : NULL;
}
